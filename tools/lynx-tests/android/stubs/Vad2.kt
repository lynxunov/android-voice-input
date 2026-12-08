package com.konovalov.vad.models
interface VadModel : AutoCloseable { fun isSpeech(audio: ShortArray): Boolean }
