"""Faithful emulation of Lynx Voice Input's segmented pipeline (PauseSegmenter.kt + MultiModelRunner.kt) with
faster-whisper standing in for transcribe.cpp. The decoding loop re-implements transcribe.cpp's Whisper recipe
(src/arch/whisper/model.cpp: temperature tiers, HF-style token compression ratio, avg logprob, no-speech skip,
'keep the last tier if none passes'), so decoding *policies* can be compared on identical audio."""
import numpy as np, webrtcvad, zlib, math, re, hashlib, time, os
SR = 16000; FR = 480

# ---------------------------------------------------------------- android-vad (WebRTC) with its hysteresis
class AndroidVad:
    def __init__(self, mode, speech_ms, silence_ms):
        self.v = webrtcvad.Vad(mode); self.max_sp = speech_ms // 30; self.max_si = silence_ms // 30; self.sp = 0; self.si = 0
    def raw(self, f16):
        return self.v.is_speech(f16.tobytes(), SR)
    def is_speech(self, f16):
        r = self.raw(f16)
        if r:
            if self.sp <= self.max_sp: self.sp += 1
            if self.sp > self.max_sp: self.si = 0; return True
        else:
            if self.si <= self.max_si: self.si += 1
            if self.si > self.max_si: self.sp = 0; return False
            elif self.sp > self.max_sp: return True
        return False

def to16(x):
    return np.trunc(np.clip(x, -1, 1) * 32767).astype(np.int16)

# ---------------------------------------------------------------- PauseSegmenter.kt (port; variants via kw)
MIN_SPEECH_FRAMES = 27; TAIL = SR // 10; HEAD = SR * 3 // 20

def segment(x, gap_ms=350, accept=None, max_s=25.0, soft_s=None, soft_gap_frames=2, smart_cut=False, rel_gate=None, rel_act_s=None, rel_nodrop=False, gate_at_max=False, rel_range=None, gate_gap_ms=None, auto_gap=None, range_s=4.0, cont_gap=None, hyst_db=None):
    """Returns list of (start, end, gap_before_ms) sample ranges (chunk = x[start:end]).
    soft_s: variant - once a chunk is longer than soft_s seconds, a silence of soft_gap_frames frames is enough;
            at max_s the cut goes to the quietest frame of the last 2 s (not mid-word)."""
    vad = AndroidVad(0, 60, 90)
    gap_frames = max(2, (gap_ms + 29) // 30)
    gate_frames = gap_frames if gate_gap_ms is None else max(2, (gate_gap_ms + 29) // 30)
    n = len(x) // FR
    pcm = to16(x)
    flags = np.array([vad.is_speech(pcm[i * FR:(i + 1) * FR]) for i in range(n)])
    energy = np.sqrt(np.mean(x[:n * FR].reshape(n, FR) ** 2, axis=1) + 1e-12)
    gated = None; bgf = None
    if rel_gate is not None:
        # a frame counts as speech for pause detection only if it is within rel_gate dB of the recent speech level
        el = 20 * np.log10(energy); S = int(4.0 * SR / FR)
        lv = np.array([np.percentile(el[max(0, i - S + 1):i + 1], 90) for i in range(n)])
        gated = flags & (el > lv - rel_gate)
        bgf = None
        if rel_range is not None:
            # situation detector: the gate only acts while background sound fills the pauses (small level range)
            S2 = int(range_s * SR / FR)
            lo = np.array([np.percentile(el[max(0, i - S2 + 1):i + 1], 10) for i in range(n)])
            hi = lv if S2 == S else np.array([np.percentile(el[max(0, i - S2 + 1):i + 1], 90) for i in range(n)])
            rng_db = hi - lo
            bgf = rng_db < rel_range
            if hyst_db is not None:   # enter background below rel_range, leave only at rel_range + hyst_db
                st = False; bl = []
                for i in range(n):
                    if i < 33: bl.append(False); continue
                    st = (rng_db[i] < rel_range) if not st else (rng_db[i] < rel_range + hyst_db); bl.append(st)
                bgf = np.array(bl)
            gated = np.where(bgf, gated, flags)
        if rel_act_s is None and not rel_nodrop: flags = gated; gated = None
    gsilent = 0; g_last_end = 0
    out = []; vetoed = None; emitted = 0
    start = 0           # absolute start of current buffer (buf[0])
    scanned = 0         # frames scanned in buffer
    speech = 0; silent = 0; last_end = 0; first_abs = -1; prev_end_abs = -1
    def gap_for(fa):
        if prev_end_abs < 0 or fa < 0: return 0
        return max(0, (fa - prev_end_abs) * 1000 // SR)
    def offer(s, e, speech_end_abs):
        nonlocal emitted, prev_end_abs, vetoed
        g = gap_for(first_abs)
        if accept is None or accept(x[s:e]):
            out.append((s, e, g)); emitted += 1; prev_end_abs = speech_end_abs
        elif vetoed is None or (e - s) > (vetoed[1] - vetoed[0]):
            vetoed = (s, e, g)
    i = 0
    while i < n:
        f_abs = i * FR
        sp = flags[i]
        scanned_samples = f_abs + FR - start
        if sp:
            if first_abs < 0: first_abs = f_abs
            speech += 1; silent = 0; last_end = scanned_samples
        else:
            silent += 1
        chunk_len_s = scanned_samples / SR
        if cont_gap is not None and bgf is not None:
            lo_db, hi_db, gb, gq = cont_gap
            t = min(1.0, max(0.0, (rng_db[i] - lo_db) / (hi_db - lo_db)))
            gap_frames = max(2, int(round((gb + t * (gq - gb)) / 30))); gate_frames = gap_frames
        elif auto_gap is not None and gated is not None and bgf is not None:
            gap_frames = max(2, ((auto_gap[1] if bgf[i] else auto_gap[0]) + 29) // 30); gate_frames = gap_frames
        need = gap_frames
        if soft_s is not None and chunk_len_s >= soft_s: need = min(gap_frames, soft_gap_frames)
        if gated is not None:
            gsilent = 0 if gated[i] else gsilent + 1
            if gated[i]: g_last_end = scanned_samples
        if gated is not None and speech >= MIN_SPEECH_FRAMES and gsilent >= gate_frames and silent < need and \
                chunk_len_s >= (rel_act_s or 0.0):
            # pause heard only by the level gate (background masks it for the VAD): cut, keep every sample
            cut = min(len(x) - start, g_last_end + TAIL)
            cut = min(cut, scanned_samples)
            offer(start, start + cut, start + g_last_end)
            start += cut
            speech = 0; silent = 0; last_end = 0; first_abs = -1; gsilent = 0
        elif speech >= MIN_SPEECH_FRAMES and silent >= need:
            cut = min(len(x) - start, last_end + TAIL)
            offer(start, start + cut, start + last_end)
            keep_from = min(max(cut, scanned_samples - HEAD), scanned_samples)
            start += keep_from
            speech = 0; silent = 0; last_end = 0; first_abs = -1
        elif scanned_samples >= max_s * SR:
            if gate_at_max and gated is not None:
                # longest level-gated pause inside the chunk (after its first 5 s); else the quietest frame of the last 2 s
                f_start = start // FR + int(5.0 * SR / FR); best = None; run_len = 0; best_len = 0
                for f in range(f_start, i + 1):
                    if not gated[f]: run_len += 1
                    else:
                        if run_len >= 3 and run_len > best_len: best_len = run_len; best = f - run_len
                        run_len = 0
                if best is not None:
                    cut_abs = best * FR + min(TAIL, best_len * FR)
                else:
                    f0 = max(start // FR, i - int(2.0 * SR / FR)); k = f0 + int(np.argmin(energy[f0:i + 1])); cut_abs = (k + 1) * FR
                offer(start, cut_abs, start + max(last_end, 0))
                start = cut_abs
                speech = 0; silent = 0; last_end = 0; first_abs = -1; gsilent = 0
                i = cut_abs // FR; continue
            if smart_cut:
                # cut at the quietest frame of the last 2 s instead of wherever 25 s ends
                f0 = max(start // FR, i - int(2.0 * SR / FR)); k = f0 + int(np.argmin(energy[f0:i + 1]))
                cut_abs = (k + 1) * FR
            else:
                cut_abs = f_abs + FR
            offer(start, cut_abs, start + max(last_end, 0))
            start = cut_abs
            speech = 0; silent = 0; last_end = 0; first_abs = -1
            if cut_abs < f_abs + FR:  # re-scan frames after the cut for the new chunk
                i = cut_abs // FR; continue
        elif speech == 0 and scanned_samples > HEAD:
            start = f_abs + FR - HEAD
        i += 1
    if len(x) - start > 0 and (speech > 0 or (emitted == 0 and vetoed is None)):
        offer(start, len(x), start + max(last_end, 0))
    if emitted == 0 and vetoed is not None: out.append(vetoed)
    return out

def chunk_contains_speech(c):
    v = AndroidVad(3, 150, 300); pcm = to16(c); n = len(c) // FR
    sp = sum(v.is_speech(pcm[i * FR:(i + 1) * FR]) for i in range(n))
    return n > 0 and sp >= 5 and sp * 5 >= n

# ---------------------------------------------------------------- transcribe.cpp Whisper recipe on faster-whisper
_models = {}
def model(name):
    if name not in _models:
        from faster_whisper import WhisperModel
        _models[name] = WhisperModel(os.path.join(os.environ.get('FW_MODELS', 'models'), f'faster-whisper-{name}'), device='cpu', compute_type='int8', cpu_threads=int(os.environ.get('THREADS', '2')))
    return _models[name]

def ends_in_loop(text):
    words = []
    for w in re.split(r'[ \n\t]+', text):
        w = ''.join(ch.lower() for ch in w if ch.isalnum() or ord(ch) >= 0x80)
        if w: words.append(w)
    for n in range(1, 17):
        need = 8 if n == 1 else (4 if n <= 6 else 3)
        if len(words) < n * need: continue
        st = len(words) - n * need
        if all(words[st + r * n + k] == words[st + k] for k in range(n) for r in range(1, need)): return True
    t = text.rstrip()
    for p in range(1, 21):
        k = max(5, -(-24 // p))
        if len(t) < p * k: continue
        tail = t[-p * k:]; unit = tail[-p:]
        if not unit.strip(): continue
        if tail == unit * k and not unit.isdigit(): return True
    return False

def comp_ratio_hf(tokens, vocab=51865):
    length = int(math.log2(vocab) / 8) + 1
    b = b''.join(int(t).to_bytes(length, 'little') for t in tokens)
    return len(b) / len(zlib.compress(b)) if b else 0.0

import pickle, os
_CACHE_FILE = os.environ.get('SIM_CACHE', 'decode_cache.pkl')
_cache = pickle.load(open(_CACHE_FILE, 'rb')) if os.path.exists(_CACHE_FILE) else {}
def save_cache():
    tmp = _CACHE_FILE + '.tmp'; pickle.dump(_cache, open(tmp, 'wb')); os.replace(tmp, _CACHE_FILE)
STATS = {'enc_s': 0.0, 'dec_passes': 0, 'dec_tokens': 0, 'wall': 0.0}

def decode(mname, audio, lang, prompt, temps, comp_th=2.4, lp_th=-1.0, nsp_th=0.6, seed=1):
    """Returns dict(text, lp, nsp, cr, T, n_fb, skipped)."""
    key = (mname, hashlib.md5(audio.tobytes()).hexdigest(), lang, prompt, tuple(temps), comp_th, lp_th, nsp_th)
    if key in _cache: r = _cache[key]; STATS['enc_s'] += r['_enc']; STATS['dec_passes'] += r['_passes']; STATS['dec_tokens'] += r['_toks']; return r
    from faster_whisper.tokenizer import Tokenizer
    m = model(mname); t0 = time.time()
    multi = m.model.is_multilingual
    tok = Tokenizer(m.hf_tokenizer, multi, task='transcribe', language=lang if multi else None)
    feats = m.feature_extractor(audio)[..., : m.feature_extractor.nb_max_frames]
    from faster_whisper.audio import pad_or_trim
    feats = pad_or_trim(feats)
    enc = m.encode(feats)
    prev = tok.encode(' ' + prompt.strip()) if prompt and prompt.strip() else []
    p = m.get_prompt(tok, prev, without_timestamps=True)
    max_len = min(448, len(p) + 224)
    nsp = None; acc = None; passes = 0; toks = 0
    for ti, T in enumerate(temps):
        kw = dict(beam_size=1) if T == 0 else dict(beam_size=1, num_hypotheses=1, sampling_topk=0, sampling_temperature=T)
        res = m.model.generate(enc, [p], max_length=max_len, return_scores=True, return_no_speech_prob=True,
                               suppress_blank=True, suppress_tokens=[-1], **kw)[0]
        passes += 1
        ids = res.sequences_ids[0]; toks += len(ids) + 1
        lp = res.scores[0] * len(ids) / (len(ids) + 1) if ids else -10.0
        if ti == 0: nsp = res.no_speech_prob
        cr = comp_ratio_hf(ids + [tok.eot])
        text = tok.decode(ids).strip()
        acc = dict(text=text, lp=lp, nsp=nsp, cr=cr, T=T, n_fb=ti, skipped=False)
        if nsp > nsp_th and lp < lp_th:
            acc['skipped'] = True; break
        if cr <= comp_th and lp >= lp_th: break
    enc_s = len(audio) / SR + 0.64
    acc.update(_enc=enc_s, _passes=passes, _toks=toks)
    STATS['enc_s'] += enc_s; STATS['dec_passes'] += passes; STATS['dec_tokens'] += toks; STATS['wall'] += time.time() - t0
    _cache[key] = acc
    return acc

def detect_lang(audio, allowed):
    m = model('small')
    key = ('lid', hashlib.md5(audio.tobytes()).hexdigest(), tuple(allowed))
    if key in _cache: return _cache[key]
    _, _, allp = m.detect_language(audio)
    best = max((p, l) for l, p in allp if l in allowed)[1]
    _cache[key] = best
    return best

# ---------------------------------------------------------------- text helpers (ports)
UNIT_RE = re.compile(r'(\S{1,8}?)\1{4,}')
def collapse_units(text):
    return UNIT_RE.sub(lambda m: m.group(0) if m.group(1).isdigit() or not m.group(1).strip() else m.group(1), text)
LG = {'long_need': 2}   # 2 = 1.10.0 draft; 3 = long units need 3 copies, or 2 plus a cut-off copy at the very end
def loop_guard(text):
    """Port of the Kotlin LoopGuard (1.10.0)."""
    text = collapse_units(text)
    w = [t for t in re.split(r'[ \n\t]', text) if t]
    if len(w) < 6: return text
    key = lambda s: ''.join(ch for ch in s if ch.isalnum()).lower()
    def periodic(fr, n):
        for pp in range(1, n // 2 + 1):
            if n % pp: continue
            if all(key(w[fr + k]) == key(w[fr + k % pp]) for k in range(pp, n)): return True
        return False
    changed = True; ever = False
    while changed:
        changed = False
        for nn in range(min(40, len(w) // 2), 0, -1):
            need = 5 if nn == 1 else (3 if nn < 7 else LG['long_need'])
            low = min(need, 2)   # long units: 2 copies are enough when a cut-off copy ends the text
            i = 0
            while i + nn * low <= len(w):
                if nn > 1 and periodic(i, nn): i += 1; continue
                reps = 1
                while i + nn * (reps + 1) <= len(w) and all(key(w[i + k]) and key(w[i + k]) == key(w[i + reps * nn + k]) for k in range(nn)): reps += 1
                after = i + nn * reps; tail = 0
                while after + tail < len(w) and tail < nn:
                    kk = key(w[after + tail])
                    if kk and (kk == key(w[i + tail]) or (after + tail == len(w) - 1 and key(w[i + tail]).startswith(kk))): tail += 1
                    else: break
                cutoff = tail >= 2 and after + tail == len(w)
                if reps >= need or (nn >= 7 and reps >= 2 and cutoff):
                    end = after + tail if cutoff else after
                    w = w[:i + nn] + w[end:]; changed = ever = True
                else: i += 1
            if changed: break
    return ' '.join(w) if ever else text

CREDIT = [r'(?i)untertitel(ung)?\b.*(amara|zdf|swr|ard|funk|im auftrag)', r'(?i)amara\.org', r'(?i)subtitles? (by|from|made)\b',
          r'(?i)thanks? for watching', r'(?i)(vielen|besten) dank fürs? (zuschauen|zuhören)', r'(?i)danke fürs? (zuschauen|zuhören)',
          r'(?i)like and subscribe', r'(?i)please subscribe']
def is_halluc(t):
    t = t.strip(); return bool(t) and len(t) <= 120 and any(re.search(c, t) for c in CREDIT)

BLANK = {"you", "oh", "ooh", "ah", "aah", "uh", "um", "hmm", "mm", "mmm", "mhm", "mm hmm", "uh huh", "huh", "la", "la la",
        "la la la", "na na", "na na na", "oh oh", "ooh ooh", "whoa", "ha", "ha ha",
        "music", "music playing", "upbeat music", "soft music", "dramatic music", "blank audio", "silence", "inaudible",
        "beep", "bell", "bell dings", "applause", "laughter", "laughs", "laughing", "cheering", "noise", "static",
        "musik", "applaus", "lachen", "stille", "musique", "rires", "música", "risas", "the end"}
def is_blank(t):
    s = re.sub(r"[^\w\s']", ' ', t.lower()); s = re.sub(r'\s+', ' ', s).strip()
    return s == '' or s in BLANK
def good_context(t, rep_rule=True):
    toks = [w for w in re.split(r"[^\w']+", t.lower()) if w]
    if len(toks) >= 6:
        if rep_rule and len(set(toks)) < 0.5 * len(toks): return False
        if sum(w.isdigit() for w in toks) > 0.5 * len(toks): return False
    return True
INTERJ = {'yeah', 'oh', 'ooh', 'ah', 'aah', 'la', 'na', 'hey', 'ha', 'mm', 'mmm', 'hmm', 'uh', 'um', 'whoa', 'woah', 'yeah', 'yo', 'huh', 'eh', 'oh-oh', 'da', 'doo', 'ba'}
def interj_only(t):
    toks = [w for w in re.split(r"[^\w'-]+", t.lower()) if w]
    return len(toks) >= 2 and all(w in INTERJ for w in toks)
def norm(t):
    t = t.lower().replace('’', "'"); t = re.sub(r"[^\w\s']", ' ', t); t = re.sub(r"(?<!\w)'|'(?!\w)", ' ', t)
    return re.sub(r'\s+', ' ', t).strip()

def wer_parts(ref, hyp):
    import jiwer
    r, h = norm(ref), norm(hyp)
    if not r: return dict(wer=float('nan'), sub=0, dele=0, ins=len(h.split()), n=0)
    if not h: return dict(wer=1.0, sub=0, dele=len(r.split()), ins=0, n=len(r.split()))
    o = jiwer.process_words(r, h)
    return dict(wer=o.wer, sub=o.substitutions, dele=o.deletions, ins=o.insertions, n=len(r.split()))

GARBAGE_RE = re.compile(r"[a-z][A-Z]|[A-Za-z]\d[A-Za-z]|#{3,}|(\w)\1{3,}")
def garbage_words(text):
    return sum(1 for w in text.split() if GARBAGE_RE.search(w))

# ---------------------------------------------------------------- the runner (MultiModelRunner segmented branch)
def run(x, policy, allowed=('en', 'de'), per_lang=True):
    LG['long_need'] = policy.get('lg_long_need', 2)
    """policy keys: gap, temps, nsp_th, lp_th, veto, ctx, soft_s, max_s, ctx_gate(lp), drop(fn on dec), annot"""
    acc = chunk_contains_speech if policy.get('veto', True) else None
    chunks = segment(x, policy.get('gap', 350), acc, max_s=policy.get('max_s', 25.0), soft_s=policy.get('soft_s'),
                     soft_gap_frames=policy.get('soft_gap_frames', 2), smart_cut=policy.get('smart_cut', False), rel_gate=policy.get('rel_gate'), rel_act_s=policy.get('rel_act_s'), rel_nodrop=policy.get('rel_nodrop', False), gate_at_max=policy.get('gate_at_max', False), rel_range=policy.get('rel_range'), gate_gap_ms=policy.get('gate_gap_ms'), auto_gap=policy.get('auto_gap'), range_s=policy.get('range_s', 4.0), cont_gap=policy.get('cont_gap'), hyst_db=policy.get('hyst_db'))
    texts = []; ctx_texts = []; info = []
    for (s, e, g) in chunks:
        c = x[s:e]
        lang = detect_lang(c, allowed)
        mname = 'small.en' if (per_lang and lang == 'en') else 'small'
        if per_lang and lang == 'en': STATS['enc_s'] += len(c) / SR + 0.64     # multilingual pass that bailed
        prompt = ''
        if policy.get('ctx', True) and ctx_texts:
            full = ' '.join(ctx_texts)
            if len(full) <= 200: prompt = full
            else:
                tail = full[-200:]; sp = tail.find(' ')
                prompt = tail[sp + 1:] if 0 <= sp < len(tail) - 1 else tail
        d = decode(mname, c, lang, prompt, policy.get('temps', (0.0,)), lp_th=policy.get('lp_th', -1.0), nsp_th=policy.get('nsp_th', 0.6))
        if policy.get('loop_retry') and not d['skipped'] and ends_in_loop(d['text']):
            d2 = decode(mname, c, lang, prompt, (0.2,), lp_th=policy.get('lp_th', -1.0), nsp_th=policy.get('nsp_th', 0.6))
            if not ends_in_loop(d2['text']): d = dict(d2, retried=True)
        t = '' if d['skipped'] else d['text']
        t = loop_guard(t.strip())
        if is_halluc(t): t = ''
        if policy.get('blank') and is_blank(t): t = ''
        if policy.get('interj') and interj_only(t): t = ''
        if policy.get('drop') and t and policy['drop'](d, c): t = ''
        if policy.get('post'): t = policy['post'](t)
        if policy.get('dup_drop') and t.strip() and texts and norm(t) == norm(texts[-1]): t = ''
        info.append(dict(s=s / SR, e=e / SR, lang=lang, model=mname, lp=round(d['lp'], 2), nsp=round(d['nsp'], 2), cr=round(d['cr'], 2), T=d['T'],
                         skipped=d['skipped'], text=t))
        if t.strip():
            texts.append(t.strip())
            dur = (e - s) / SR; nw = len(norm(t).split())
            sparse = policy.get('ctx_rate') is not None and dur >= 4.0 and nw / dur < policy['ctx_rate']
            if policy.get('ctx_good') and not good_context(t, policy.get('rep_rule', True)): sparse = True
            if (not policy.get('ctx_gate') or policy['ctx_gate'](d)) and not sparse: ctx_texts.append(t.strip())
    return ' '.join(texts), chunks, info
