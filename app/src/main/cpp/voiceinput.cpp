#include <string>
#include <vector>
#include <map>
#include <cctype>
#include <cmath>
#include <cstring>
#include <chrono>
#include <jni.h>
#include <bits/sysconf.h>
#include "defines.h"
#include "voiceinput.h"
#include "jni_common.h"
#include "transcribe.h"
#include "transcribe/whisper.h"
#include "transcribe/parakeet.h"
#include "transcribe/asr4all.h"
#include "lynx_gaps.h"

std::string jstring2string(JNIEnv *env, jstring jStr) {
    if(jStr == nullptr) {
        AKLOGE("jstring is null!");
        return "";
    }

    const jsize stringUtf8Length = env->GetStringUTFLength(jStr);
    if (stringUtf8Length <= 0) {
        return "";
    }
    // Heap buffer (a stack VLA could overflow on very long input)
    std::vector<char> stringChars((size_t)stringUtf8Length + 1, '\0');
    env->GetStringUTFRegion(jStr, 0, env->GetStringLength(jStr), stringChars.data());
    stringChars[stringUtf8Length] = '\0';

    return {stringChars.data()};
}

jstring string2jstring(JNIEnv *env, const char *str) {
    jobject bb = env->NewDirectByteBuffer((void *)str, strlen(str));

    jclass cls_Charset = env->FindClass("java/nio/charset/Charset");
    jmethodID mid_Charset_forName = env->GetStaticMethodID(cls_Charset, "forName", "(Ljava/lang/String;)Ljava/nio/charset/Charset;");
    jstring utf8Name = env->NewStringUTF("UTF-8");
    jobject charset = env->CallStaticObjectMethod(cls_Charset, mid_Charset_forName, utf8Name);
    env->DeleteLocalRef(utf8Name);

    jmethodID mid_Charset_decode = env->GetMethodID(cls_Charset, "decode", "(Ljava/nio/ByteBuffer;)Ljava/nio/CharBuffer;");
    jobject cb = env->CallObjectMethod(charset, mid_Charset_decode, bb);
    env->DeleteLocalRef(bb);

    jclass cls_CharBuffer = env->FindClass("java/nio/CharBuffer");
    jmethodID mid_CharBuffer_toString = env->GetMethodID(cls_CharBuffer, "toString", "()Ljava/lang/String;");
    jstring s = (jstring)env->CallObjectMethod(cb, mid_CharBuffer_toString);

    // Fork: release local references (this runs for every partial result)
    env->DeleteLocalRef(cb);
    env->DeleteLocalRef(charset);
    env->DeleteLocalRef(cls_Charset);
    env->DeleteLocalRef(cls_CharBuffer);

    return s;
}

// Fork: releases pinned/copied Java float arrays on every exit path
struct FloatArrayGuard {
    JNIEnv *env;
    jfloatArray array;
    jfloat *data;
    FloatArrayGuard(JNIEnv *e, jfloatArray a) : env(e), array(a), data(e->GetFloatArrayElements(a, nullptr)) {}
    ~FloatArrayGuard() { if (data != nullptr) env->ReleaseFloatArrayElements(array, data, JNI_ABORT); }
    FloatArrayGuard(const FloatArrayGuard &) = delete;
    FloatArrayGuard &operator=(const FloatArrayGuard &) = delete;
};

struct whisper_context {
    int x;
};

// Fork: greedy-loop watch of one transcribe_run (see loop_poll).
struct LoopWatch {
    bool armed = false;      // the run has replaced the previous run's text
    size_t checked_len = 0;
};

struct WhisperModelState {
    JNIEnv *env = nullptr;
    struct transcribe_session *session = nullptr;

    volatile int cancel_flag = 0;
    jobject partial_result_instance;
    jmethodID partial_result_method;

    size_t ticker = 0;
    size_t last_partial_emit = 0;
    size_t last_exit = 0;
    size_t inference_time = 0;
    size_t preview_every = 0;

    // Fork: greedy-loop early stop (see ends_in_loop)
    bool loop_check = false;
    bool runaway = false;
    LoopWatch loop_watch;
    std::string runaway_text;

    // Fork 1.16.0: the encoder sees at least this much time (50 = 1 s), see WhisperGGML.minAudioContext
    int min_audio_ctx = 160;

    // Fork 1.15.0: words of the last offline run with their times (Parakeet only)
    std::vector<lynx::Word> words;
};

// Fork: true if the decoded text ends in the same group of 1..6 words repeated (4x; a single word 8x; 7..16 words 3x). Greedy
// Whisper decoding that falls into such a loop never leaves it and runs to the 256-token limit (seconds of
// wasted decoder time on a phone, typical for music and noise). The repeats are collapsed afterwards anyway
// (LoopGuard in Kotlin), so stopping here loses nothing.
static bool ends_in_loop(const char *text) {
    std::vector<std::string> words;
    std::string cur;
    for (const char *p = text; ; p++) {
        const unsigned char c = (unsigned char)*p;
        if (c == '\0' || c == ' ' || c == '\n' || c == '\t') {
            if (!cur.empty()) { words.push_back(cur); cur.clear(); }
            if (c == '\0') break;
        } else if (c >= 0x80 || isalnum(c)) {
            cur.push_back((char)tolower(c));
        }
    }
    const size_t n_words = words.size();
    for (size_t n = 1; n <= 16; n++) {
        // 1.10.0: whole sentences (7..16 words) looped too (a 13-word sentence x6 on a song): 3 copies are enough
        const size_t need = (n == 1) ? 8 : (n <= 6 ? 4 : 3);
        if (n_words < n * need) continue;
        const size_t start = n_words - n * need;
        bool same = true;
        for (size_t k = 0; k < n && same; k++) {
            if (words[start + k].empty()) { same = false; break; }
            for (size_t r = 1; r < need; r++) {
                if (words[start + r * n + k] != words[start + k]) { same = false; break; }
            }
        }
        if (same) return true;
    }
    // Loops without spaces ("9,9,9,9,9,9,9,9,9,9,9,9", "lalalalalala"): the tail is one short unit repeated.
    const size_t len = strlen(text);
    size_t end = len;
    while (end > 0 && (text[end - 1] == ' ' || text[end - 1] == '\n')) end--;
    for (size_t unit = 1; unit <= 20; unit++) {
        size_t reps = (24 + unit - 1) / unit;
        if (reps < 5) reps = 5;
        if (end < unit * reps) continue;
        const char *u = text + end - unit;
        size_t digits = 0, blanks = 0;
        for (size_t k = 0; k < unit; k++) {
            if (isdigit((unsigned char)u[k])) digits++;
            if (u[k] == ' ') blanks++;
        }
        // "1000000000" and thousands groups (",000") are numbers, not loops
        if (blanks == unit || digits == unit || (digits == 3 && unit <= 5)) continue;
        bool same = true;
        for (size_t r = 1; r < reps && same; r++) {
            if (memcmp(text + end - (r + 1) * unit, u, unit) != 0) same = false;
        }
        if (same) return true;
    }
    return false;
}

// Fork (1.11.0): decides after every decoded token whether the run is stuck in a loop. transcribe.cpp polls the abort
// callback once at the very start of transcribe_run, BEFORE it clears the previous result - so the first text seen is
// the PREVIOUS run's text. 1.9.0/1.10.0 checked it: once one chunk ended in a loop, every later chunk was stopped at
// once and returned that same old text, which the runner then dropped as a repeat - a song came out as 1-3 words.
// The watch is armed only when the run's own (empty) text appears; text before that is ignored.
static bool loop_poll(LoopWatch &w, const char *text) {
    if (!w.armed) {
        if (text == nullptr || text[0] == '\0') { w.armed = true; w.checked_len = 0; }
        return false;
    }
    if (text == nullptr) return false;
    const size_t len = strlen(text);
    if (len == w.checked_len) return false;
    w.checked_len = len;
    return ends_in_loop(text);
}

void log_callback(transcribe_log_level level, const char *msg, void *userdata) {
    // Fork (privacy): only engine errors are logged. Informational/debug messages are dropped because a
    // verbose engine build could echo decoded text (= what the user dictated) into logcat.
    if(level >= TRANSCRIBE_LOG_LEVEL_ERROR) {
        AKLOGE("[transcribe:%d] %s", level, msg);
    }
}

bool abort_callback(void* userdata) {
    auto *state = reinterpret_cast<WhisperModelState *>(userdata);
    if(state->cancel_flag) {
        return true;
    }

    // Fork: polled after every decoded token; the partial text is committed before each poll.
    if(state->loop_check && state->session != nullptr) {
        const char *text = transcribe_full_text(state->session);
        if(loop_poll(state->loop_watch, text)) {
            state->runaway_text = text;
            state->runaway = true;
            return true;
        }
    }

    /*
    if(state->partial_result_instance && state->partial_result_method) {
        const char* text = transcribe_full_text(state->session);
        if(text == nullptr) {
            AKLOGE("No text?");
        } else if(text[0] == '\0') {
            AKLOGE("Text is blank?");
        } else {
            jstring pjstr = string2jstring(state->env, text);
            state->env->CallVoidMethod(state->partial_result_instance, state->partial_result_method,
                                       pjstr);
            state->env->DeleteLocalRef(pjstr);
        }
    }
    */
    return false;
}

static jlong WhisperGGML_open(JNIEnv *env, jclass clazz, jstring model_dir, jint threads) {
    std::string model_dir_str = jstring2string(env, model_dir);

    // Value-initialised (all fields zero / default). Fork: no memset - the struct now holds a std::string.
    auto *state = new WhisperModelState();

    AKLOGE("[whisper] WhisperGGML_open from %s", model_dir_str.c_str());
    struct transcribe_model_load_params mlparams;
    transcribe_model_load_params_init(&mlparams);
    mlparams.backend = TRANSCRIBE_BACKEND_CPU;

    long num_procs = sysconf(_SC_NPROCESSORS_ONLN) / 2;
    if(num_procs < 1 || num_procs > 4) num_procs = 4; // Make sure the number is sane*/
    // Fork 1.13.0: the app passes the number of performance cores (or the user's choice); <= 0 keeps the default above.
    if(threads > 0) num_procs = threads > 16 ? 16 : threads;
    AKLOGE("[whisper] using %ld threads", num_procs);

    struct transcribe_session_params sparams;
    transcribe_session_params_init(&sparams);
    sparams.n_threads = (int)num_procs;

    auto result = transcribe_open(model_dir_str.c_str(), &mlparams, &sparams, &state->session);

    if(!state->session || result != TRANSCRIBE_OK){
        AKLOGE("Failed to initialize whisper_context from path '%s' with error: %s", model_dir_str.c_str(), transcribe_status_string(result));
        delete state;

        if(result == TRANSCRIBE_ERR_GGUF || result == TRANSCRIBE_ERR_UNSUPPORTED_ARCH) {
            return 1L;
        }

        return 0L;
    }

    AKLOGE("[whisper] WhisperGGML_open success!");
    transcribe_set_abort_callback(state->session, abort_callback, (void*)state);
    return reinterpret_cast<jlong>(state);
}

static std::string narrowLanguageCode(const char *language, struct transcribe_capabilities *capabilities) {
    size_t len_ref = strlen(language);

    std::string result;
    bool exact_match = false;
    for(int i=0; i<capabilities->n_languages; i++) {
        size_t len_cmp = strlen(capabilities->languages[i]);
        if(strncmp(capabilities->languages[i], language, std::min(len_ref, len_cmp)) == 0) {
            if(len_cmp == len_ref) return capabilities->languages[i];

            if(result.empty()) result = capabilities->languages[i];
        }
    }

    return result;
}

static std::string languageArrayToMergedString(JNIEnv *env, jobjectArray languages, struct transcribe_capabilities *capabilities) {
    std::string language_hint;
    int num_languages = env->GetArrayLength(languages);
    for (int i=0; i<num_languages; i++) {
        jstring jstr = static_cast<jstring>(env->GetObjectArrayElement(languages, i));
        std::string str = jstring2string(env, jstr);

        std::string narrowed = narrowLanguageCode(str.c_str(), capabilities);
        if(narrowed.empty() && str == "no") {
            // we refer to norwegian as "no" but parakeet refers to it by "nb" (Norwegian Bokmål)
            narrowed = narrowLanguageCode("nb", capabilities);
        }

        language_hint.append(narrowed);
        if(i < (num_languages - 1) && !narrowed.empty()) {
            language_hint.append(",");
        }
    }

    return language_hint;
}

// Fork 1.15.0: the words of the last run with their times. Parakeet can fall silent for whole sentences after a change of
// language (see lynx_gaps.h): stretches that hold speech but got no words are decoded again on their own and their words
// put in place. Times are relative to the whole recording ([offset_ms] = where this part starts). False if cancelled.
static bool parakeet_words(WhisperModelState *state, const struct transcribe_run_params *params, const float *samples, int n, int64_t offset_ms, int depth, std::vector<lynx::Word> &out) {
    struct transcribe_session *session = state->session;
    // copies: the rows belong to the session and are gone with the next run
    std::vector<lynx::Word> words;
    const int n_words = transcribe_n_words(session);
    for(int i = 0; i < n_words; i++) {
        struct transcribe_word w;
        transcribe_word_init(&w);
        if(transcribe_get_word(session, i, &w) == TRANSCRIBE_OK && w.text != nullptr) words.push_back({w.text, w.t0_ms, w.t1_ms});
    }
    const auto gaps = depth < 3 ? lynx::find_gaps(words, samples, n) : std::vector<lynx::Gap>();
    if(!gaps.empty()) AKLOGI("[parakeet] %d stretch(es) of speech without words, decoding again", (int)gaps.size());
    size_t next = 0;
    for(size_t w = 0; w <= words.size(); w++) {
        if(next < gaps.size() && gaps[next].at == w) {
            const lynx::Gap &g = gaps[next++];
            // the same stretch as a whole again would only give the same answer
            if(g.to - g.from < n - lynx::kRate / 2) {
                const auto status = transcribe_run(session, samples + g.from, g.to - g.from, params);
                if(status == TRANSCRIBE_ERR_ABORTED) return false;
                if(status == TRANSCRIBE_OK && !parakeet_words(state, params, samples + g.from, g.to - g.from, offset_ms + g.from / 16, depth + 1, out)) return false;
            }
        }
        if(w < words.size()) out.push_back({words[w].text, words[w].t0_ms + offset_ms, words[w].t1_ms + offset_ms});
    }
    return true;
}

static jstring WhisperGGML_infer(JNIEnv *env, jobject instance, jlong handle, jfloatArray samples_array, jstring prompt, jobjectArray languages, jobjectArray bail_languages) {
    auto *state = reinterpret_cast<WhisperModelState *>(handle);
    state->cancel_flag = 0;

    struct transcribe_capabilities capabilities;
    transcribe_capabilities_init(&capabilities);
    transcribe_model_get_capabilities(transcribe_get_model(state->session), &capabilities);

    std::string language_hint = languageArrayToMergedString(env, languages, &capabilities);
    std::string bail_language_hint = languageArrayToMergedString(env, bail_languages, &capabilities);
    std::string prompt_str;

    const bool parakeet = strcmp(transcribe_model_arch_string(transcribe_get_model(state->session)), "parakeet") == 0;
    if(parakeet) {
        if(language_hint.find(',') != std::string::npos) {
            AKLOGE("Parakeet/Nemotron do not support multilingual, clearing hint");
            language_hint = "";
        }
    }

    state->env = env;
    state->partial_result_instance = instance;
    state->partial_result_method = env->GetMethodID(
        env->GetObjectClass(instance),
        "invokePartialResult",
          "(Ljava/lang/String;)V");

    int num_samples = env->GetArrayLength(samples_array);
    FloatArrayGuard samples_guard(env, samples_array);
    jfloat *samples = samples_guard.data;


    struct transcribe_whisper_run_ext wp;

    struct transcribe_run_params params;
    transcribe_run_params_init(&params);
    params.task = TRANSCRIBE_TASK_TRANSCRIBE;
    params.timestamps = TRANSCRIBE_TIMESTAMPS_NONE;
    params.language = language_hint.c_str();
    params.keep_special_tags = false;
    //params.spec_k_drafts = 0;
    params.bail_languages = bail_language_hint.c_str();

    bool whisper_ext = false;
    if(transcribe_model_accepts_ext_kind(
            transcribe_get_model(state->session),
            TRANSCRIBE_EXT_SLOT_RUN,
            TRANSCRIBE_EXT_KIND_WHISPER_RUN
    )) {
        whisper_ext = true;
        transcribe_whisper_run_ext_init(&wp);

        wp.audio_ctx = std::max(state->min_audio_ctx, std::min(1500, (int)ceil((double)num_samples / (double)(320.0)) + 32));

        // Fork: greedy decoding only (as FUTO's whisper.cpp integration had: temperature_inc = 0). The
        // transcribe.cpp default re-decodes up to 5 more times at temperature 0.2 .. 1.0 whenever the average
        // log-probability is below -1 (music, noise, mumbling) and then keeps the LAST, hottest result: random
        // word salad ("copNHijah hypoc3y") at up to 6x the decoding time. Loops are collapsed in Kotlin instead.
        wp.temperature_inc = 0.0f;
        wp.seed = 1;

        if(prompt) {
            auto p = jstring2string(env, prompt);
            // Fork: "glossary \x01 context" - the part after \x01 is earlier text used as plain context
            std::string context_text;
            auto sep = p.find('\x01');
            if(sep != std::string::npos) {
                context_text = p.substr(sep + 1);
                p = p.substr(0, sep);
            }
            if(!p.empty()) {
                if(language_hint == "en") {
                    prompt_str.append("(Glossary: ");
                } else {
                    prompt_str.append("(");
                }
                for(const char c : p) {
                    if(c == '\n') prompt_str.append(", ");
                    else prompt_str.push_back(c);
                }
                if(prompt_str.size() >= 2 && prompt_str.compare(prompt_str.size() - 2, 2, ", ") == 0) {
                    prompt_str.pop_back();
                    prompt_str.pop_back();
                }
                prompt_str.append(")");
            }
            if(!context_text.empty()) {
                if(!prompt_str.empty()) prompt_str.append(" ");
                prompt_str.append(context_text);
            }
        }

        if(language_hint == "zh") {
            prompt_str.append(" [简体]");
        }

        wp.initial_prompt = prompt_str.c_str();
        AKLOGI("Initial prompt for [%s]: %d chars", language_hint.c_str(), (int) prompt_str.size());

        params.family = &wp.ext;
    }

    // Fork 1.15.0: word times show where speech was skipped
    state->words.clear();
    if(parakeet) params.timestamps = TRANSCRIBE_TIMESTAMPS_WORD;

    // Fork: loop early-stop only for runs that fit one 30 s window (a stop ends the whole run).
    state->loop_check = whisper_ext && num_samples <= 16000 * 30;
    state->runaway = false;
    state->loop_watch = LoopWatch();
    state->runaway_text.clear();

    auto result = transcribe_run(state->session, samples, num_samples, &params);

    if(result == TRANSCRIBE_ERR_ABORTED && state->runaway && !state->cancel_flag) {
        // Fork: the greedy decode fell into a loop. One more decode at a low sampling temperature (fixed seed,
        // so the result is reproducible) usually reads the audio properly; if it loops as well, the greedy
        // text is returned and its repeats are collapsed in Kotlin.
        AKLOGE("[whisper] decoding loop stopped early, retrying once");
        std::string looped = state->runaway_text;
        state->runaway = false;
        state->loop_watch = LoopWatch();
        state->runaway_text.clear();
        wp.temperature = 0.2f;
        result = transcribe_run(state->session, samples, num_samples, &params);
        if(result == TRANSCRIBE_ERR_ABORTED && state->runaway && !state->cancel_flag) {
            state->loop_check = false;
            return string2jstring(env, looped.c_str());
        }
    }
    state->loop_check = false;

    std::string output;
    if(result == TRANSCRIBE_ERR_LANG_BAILED) {
        auto language = transcribe_detected_language(state->session);
        if(language == nullptr || language[0] == '\0') {
            AKLOGE("Bailed due to language detection which is null/blank!");
            return 0;
        }

        output = "<>CANCELLED<> lang=";
        output.append(language);

        jstring jstr = string2jstring(env, output.c_str());
        return jstr;
    }

    if(result == TRANSCRIBE_ERR_ABORTED) {
        output = "<>CANCELLED<> flag";

        jstring jstr = string2jstring(env, output.c_str());
        return jstr;
    }

    if(result != TRANSCRIBE_OK) {
        AKLOGE("Failed to run! Status: %s", transcribe_status_string(result));
        return 0;
    }

    if(parakeet) {
        const char *full = transcribe_full_text(state->session);
        std::string text = full != nullptr ? full : "";
        if(transcribe_n_words(state->session) > 0 || text.empty()) {
            if(!parakeet_words(state, &params, samples, num_samples, 0, 0, state->words)) return string2jstring(env, "<>CANCELLED<> flag");
            text = lynx::join_words(state->words);
        }
        return string2jstring(env, lynx::strip_unk(text).c_str());
    }

    auto txt = transcribe_full_text(state->session);
    return string2jstring(env, txt);
}

static jboolean WhisperGGML_startStream(JNIEnv *env, jobject instance, jlong handle, jstring prompt, jobjectArray languages, jobjectArray bail_languages, jint tier) {
    auto *state = reinterpret_cast<WhisperModelState *>(handle);
    state->cancel_flag = 0;

    struct transcribe_capabilities capabilities;
    transcribe_capabilities_init(&capabilities);
    transcribe_model_get_capabilities(transcribe_get_model(state->session), &capabilities);

    std::string language_hint = languageArrayToMergedString(env, languages, &capabilities);
    std::string bail_language_hint = languageArrayToMergedString(env, bail_languages, &capabilities);
    std::string prompt_str = prompt ? jstring2string(env, prompt) : "";

    if(strcmp(transcribe_model_arch_string(transcribe_get_model(state->session)),
              "parakeet") == 0) {
        if(language_hint.find(',') != std::string::npos) {
            AKLOGE("Parakeet/Nemotron do not support multilingual, clearing hint");
            language_hint = "";
        }
    }

    state->env = env;
    state->partial_result_instance = instance;
    state->partial_result_method = env->GetMethodID(
            env->GetObjectClass(instance),
            "invokePartialResult",
            "(Ljava/lang/String;)V");

    struct transcribe_asr4all_stream_ext a4ap;
    struct transcribe_parakeet_stream_ext pkp;

    struct transcribe_stream_params s_params;
    struct transcribe_run_params r_params;
    transcribe_stream_params_init(&s_params);
    transcribe_run_params_init(&r_params);

    r_params.task = TRANSCRIBE_TASK_TRANSCRIBE;
    r_params.timestamps = TRANSCRIBE_TIMESTAMPS_NONE;
    r_params.language = language_hint.c_str();
    r_params.keep_special_tags = false;
    r_params.bail_languages = bail_language_hint.c_str();

    if(transcribe_model_accepts_ext_kind(
            transcribe_get_model(state->session),
            TRANSCRIBE_EXT_SLOT_STREAM,
            TRANSCRIBE_EXT_KIND_ASR4ALL_STREAM
    )) {
        transcribe_asr4all_stream_ext_init(&a4ap);

        a4ap.custom_dictionary = prompt_str.empty() ? NULL : prompt_str.c_str();

        if(tier <= 0) {
            a4ap.commit_frames = 16;
            a4ap.right_ctx_frames = 4;
            state->preview_every = 2000;
        } else if(tier == 1) {
            a4ap.commit_frames = 32;
            a4ap.right_ctx_frames = 8;
            state->preview_every = 4000;
        } else if(tier >= 2) {
            a4ap.commit_frames = 64;
            a4ap.right_ctx_frames = 16;
            state->preview_every = 8000;
        } /*else {
            a4ap.commit_frames = 512;
            a4ap.right_ctx_frames = 32;
            a4ap.lookahead_frames = 162;

            if(tier == 1) a4ap.commit_frames = 128;
            if(tier == 2) a4ap.commit_frames = 256;
        }*/

        s_params.family = &a4ap.ext;
    }else if(transcribe_model_accepts_ext_kind(
            transcribe_get_model(state->session),
            TRANSCRIBE_EXT_SLOT_STREAM,
            TRANSCRIBE_EXT_KIND_PARAKEET_STREAM
    )) {
        transcribe_parakeet_stream_ext_init(&pkp);

        // att_context_right = 0 doesn't really run on mobile
        if(tier <= 0) {
            if(strcmp(transcribe_model_variant_string(transcribe_get_model(state->session)), "nemotron-3.5-asr-streaming-0.6b") == 0) {
                pkp.att_context_right = 3;
            } else {
                pkp.att_context_right = 1;
            }
        } else if(tier == 1) {
            pkp.att_context_right = 6;
        } else {
            pkp.att_context_right = 13;
        }

        state->preview_every = 0;

        s_params.family = &pkp.ext;
    }

    //AKLOGE("variant is %s", transcribe_model_variant_string(transcribe_get_model(state->session)));

    state->ticker = 0;
    state->inference_time = 0;

    auto result = transcribe_stream_begin(state->session, &r_params, &s_params) == TRANSCRIBE_OK;
    if(!result && a4ap.custom_dictionary != NULL && s_params.family == &a4ap.ext) {
        // needs updated gguf
        AKLOGE("Failed to start stream with custom dictionary. Retrying with it cleared.");
        a4ap.custom_dictionary = NULL;
        result = transcribe_stream_begin(state->session, &r_params, &s_params) == TRANSCRIBE_OK;
        if(!result) {
            AKLOGE("Failed anyway.");
        }
    }

    return result;
}

static jboolean WhisperGGML_feedStream(JNIEnv *env, jobject instance, jlong handle, jfloatArray samples_array) {
    auto *state = reinterpret_cast<WhisperModelState *>(handle);
    state->cancel_flag = 0;

    state->env = env;
    state->partial_result_instance = instance;
    state->partial_result_method = env->GetMethodID(
            env->GetObjectClass(instance),
            "invokePartialResult",
            "(Ljava/lang/String;)V");

    int num_samples = env->GetArrayLength(samples_array);
    FloatArrayGuard samples_guard(env, samples_array);
    jfloat *samples = samples_guard.data;

    auto t0 = duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();

    bool is_ahead = (state->last_exit - t0) > ((num_samples / 16) * 3 / 2);

    transcribe_status status;
    struct transcribe_stream_update result;
    transcribe_stream_update_init(&result);
    if((status = transcribe_stream_feed(state->session, samples, num_samples, &result)) != TRANSCRIBE_OK) {
        AKLOGE("stream feed failed! %s", transcribe_status_string(status));
        return false;
    }

    auto t1 = duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();


    bool preview = (state->preview_every > 0) && (state->ticker - state->last_partial_emit) > state->preview_every;
    if(is_ahead && preview && (status = transcribe_stream_feed(state->session, nullptr, 0, &result)) != TRANSCRIBE_OK) {
        AKLOGE("stream tail feed failed! %s", transcribe_status_string(status));
        // non critical
    }

    if(preview) state->last_partial_emit = state->ticker;
    state->ticker += num_samples;

    auto t2 = duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();

    struct transcribe_stream_text text_result;
    transcribe_stream_text_init(&text_result);
    if ((status = transcribe_stream_get_text(state->session, &text_result)) != TRANSCRIBE_OK) {
        AKLOGE("stream get_text failed! %s", transcribe_status_string(status));
        return false;
    }


    auto t3 = duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();

    //AKLOGI("[%d] processed %d samples in %d ms + %d ms + %d ms (%s)", state->ticker, num_samples, (int)(t1-t0), (int)(t2-t1), (int)(t3-t1), preview ? "previewed" : "no");

    if (text_result.full_text != nullptr) {
        jstring pjstr = string2jstring(env, text_result.full_text);
        state->env->CallVoidMethod(state->partial_result_instance, state->partial_result_method,
                                   pjstr);
        state->env->DeleteLocalRef(pjstr);
    }

    state->last_exit = duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    state->inference_time += state->last_exit - t0;

    double xRT = (((double)state->ticker) / 16.0) / ((double)(state->inference_time));
    //AKLOGI("xRT = %.2f txt=[%s]", (float)xRT, text_result.full_text);
    if(xRT < 0.8 && (state->ticker > 32000)) {
        AKLOGE("Falling back to offline.");
        std::string s = text_result.full_text;
        s.append(" [...]");
        jstring pjstr = string2jstring(env, s.c_str());
        state->env->CallVoidMethod(state->partial_result_instance, state->partial_result_method, pjstr);
        state->env->DeleteLocalRef(pjstr);
        return false;
    }

    return true;
}

static jstring WhisperGGML_stopStream(JNIEnv *env, jobject instance, jlong handle, jboolean finalize) {
    auto *state = reinterpret_cast<WhisperModelState *>(handle);
    state->cancel_flag = 0;
    state->env = env;

    if(!finalize) {
        transcribe_stream_reset(state->session);
        return nullptr;
    }

    transcribe_status status;
    struct transcribe_stream_update result;
    transcribe_stream_update_init(&result);
    if((status = transcribe_stream_finalize(state->session, &result)) != TRANSCRIBE_OK) {
        AKLOGE("stream finalize failed! %s", transcribe_status_string(status));
        return nullptr;
    }

    struct transcribe_stream_text text_result;
    transcribe_stream_text_init(&text_result);
    if((status = transcribe_stream_get_text(state->session, &text_result)) != TRANSCRIBE_OK) {
        AKLOGE("stream get_text failed! %s", transcribe_status_string(status));
        return nullptr;
    }

    jstring pjstr = string2jstring(state->env, text_result.full_text);
    return pjstr;
}


static void WhisperGGML_close(JNIEnv *env, jclass clazz, jlong handle) {
    auto *state = reinterpret_cast<WhisperModelState *>(handle);
    if(!state) return;

    transcribe_session_free(state->session);

    delete state;
}

static void WhisperGGML_cancel(JNIEnv *env, jclass clazz, jlong handle) {
    auto *state = reinterpret_cast<WhisperModelState *>(handle);
    if (state == nullptr) return;
    state->cancel_flag = 1;
}

// Fork: language the engine detected for the last run ("" if unknown)
static jstring WhisperGGML_detectedLanguage(JNIEnv *env, jclass clazz, jlong handle) {
    auto *state = reinterpret_cast<WhisperModelState *>(handle);
    if (state == nullptr || state->session == nullptr) return env->NewStringUTF("");
    const char *language = transcribe_detected_language(state->session);
    return env->NewStringUTF(language != nullptr ? language : "");
}

// Fork 1.15.0: "start ms <TAB> word" per line for the last offline run; "" if the engine gives no word times
static jstring WhisperGGML_lastWords(JNIEnv *env, jclass clazz, jlong handle) {
    auto *state = reinterpret_cast<WhisperModelState *>(handle);
    std::string s;
    if (state != nullptr) for (const auto &w : state->words) {
        const std::string t = lynx::strip_unk(w.text);
        if (!t.empty()) s += std::to_string(w.t0_ms) + "\t" + t + "\n";
    }
    return string2jstring(env, s.c_str());
}

// Fork 1.16.0: how sure Whisper was of its last text: mean log probability per token (0 = certain); NaN if unknown.
static jfloat WhisperGGML_lastConfidence(JNIEnv *env, jclass clazz, jlong handle) {
    auto *state = reinterpret_cast<WhisperModelState *>(handle);
    if (state == nullptr || state->session == nullptr || transcribe_get_whisper_chunk_count(state->session) < 1) return NAN;
    struct transcribe_whisper_chunk_trace trace;
    transcribe_whisper_chunk_trace_init(&trace);
    if (transcribe_get_whisper_chunk_trace(state->session, 0, &trace) != TRANSCRIBE_OK) return NAN;
    return trace.avg_logprob;
}

// Fork 1.16.0
static void WhisperGGML_setMinAudioContext(JNIEnv *env, jclass clazz, jlong handle, jint frames) {
    auto *state = reinterpret_cast<WhisperModelState *>(handle);
    if (state != nullptr) state->min_audio_ctx = std::max(160, std::min(1500, (int) frames));
}

static const JNINativeMethod sMethods[] = {
        {
                const_cast<char *>("setMinAudioContextNative"),
                const_cast<char *>("(JI)V"),
                reinterpret_cast<void *>(WhisperGGML_setMinAudioContext)
        },
        {
                const_cast<char *>("lastConfidenceNative"),
                const_cast<char *>("(J)F"),
                reinterpret_cast<void *>(WhisperGGML_lastConfidence)
        },
        {
                const_cast<char *>("lastWordsNative"),
                const_cast<char *>("(J)Ljava/lang/String;"),
                reinterpret_cast<void *>(WhisperGGML_lastWords)
        },
        {
                const_cast<char *>("openNative"),
                const_cast<char *>("(Ljava/lang/String;I)J"),
                reinterpret_cast<void *>(WhisperGGML_open)
        },
        {
                const_cast<char *>("offlineInferNative"),
                const_cast<char *>("(J[FLjava/lang/String;[Ljava/lang/String;[Ljava/lang/String;)Ljava/lang/String;"),
                reinterpret_cast<void *>(WhisperGGML_infer)
        },
        {
                const_cast<char *>("startStreamNative"),
                const_cast<char *>("(JLjava/lang/String;[Ljava/lang/String;[Ljava/lang/String;I)Z"),
                reinterpret_cast<void *>(WhisperGGML_startStream)
        },
        {
                const_cast<char *>("feedStreamNative"),
                const_cast<char *>("(J[F)Z"),
                reinterpret_cast<void *>(WhisperGGML_feedStream)
        },
        {
                const_cast<char *>("stopStreamNative"),
                const_cast<char *>("(JZ)Ljava/lang/String;"),
                reinterpret_cast<void *>(WhisperGGML_stopStream)
        },
        {
                const_cast<char *>("detectedLanguageNative"),
                const_cast<char *>("(J)Ljava/lang/String;"),
                reinterpret_cast<void *>(WhisperGGML_detectedLanguage)
        },
        {
                const_cast<char *>("cancelNative"),
                const_cast<char *>("(J)V"),
                reinterpret_cast<void *>(WhisperGGML_cancel)
        },
        {
                const_cast<char *>("closeNative"),
                const_cast<char *>("(J)V"),
                reinterpret_cast<void *>(WhisperGGML_close)
        }
};

int register_WhisperGGML(JNIEnv *env) {
    transcribe_log_set(log_callback, nullptr);

    const char *const kClassPathName = "org/futo/voiceinput/shared/ggml/WhisperGGML";
    return registerNativeMethods(env, kClassPathName, sMethods, NELEMS(sMethods));
}