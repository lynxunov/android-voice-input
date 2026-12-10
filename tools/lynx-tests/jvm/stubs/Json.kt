package org.json

// Small working stand-in for Android's org.json (only what the fork uses), so JSON round trips can be tested on the JVM.
class JSONException(msg: String) : RuntimeException(msg)

class JSONObject() {
    internal val map = LinkedHashMap<String, Any?>()

    constructor(s: String) : this() {
        val v = Parser(s).value()
        if (v !is JSONObject) throw JSONException("not an object")
        map.putAll(v.map)
    }

    fun getJSONArray(n: String): JSONArray = map[n] as? JSONArray ?: throw JSONException("no array $n")
    fun getJSONObject(n: String): JSONObject = map[n] as? JSONObject ?: throw JSONException("no object $n")
    fun optJSONArray(n: String): JSONArray? = map[n] as? JSONArray
    fun optJSONObject(n: String): JSONObject? = map[n] as? JSONObject
    fun optString(n: String, d: String = ""): String = (map[n] as? String) ?: d
    fun getString(n: String): String = map[n] as? String ?: throw JSONException("no string $n")
    fun put(n: String, v: Any?): JSONObject { map[n] = v; return this }
    fun keys(): Iterator<String> = map.keys.toList().iterator()
    override fun toString(): String = map.entries.joinToString(",", "{", "}") { (k, v) -> quote(k) + ":" + render(v) }
}

class JSONArray() {
    internal val list = ArrayList<Any?>()
    constructor(c: Collection<*>) : this() { list.addAll(c) }
    fun length(): Int = list.size
    fun getJSONObject(i: Int): JSONObject = list[i] as? JSONObject ?: throw JSONException("no object at $i")
    fun getString(i: Int): String = list[i] as? String ?: throw JSONException("no string at $i")
    fun put(v: Any?): JSONArray { list.add(v); return this }
    override fun toString(): String = list.joinToString(",", "[", "]") { render(it) }
}

private fun quote(s: String) = buildString {
    append('"')
    for (c in s) when (c) {
        '"' -> append("\\\""); '\\' -> append("\\\\"); '\n' -> append("\\n"); '\t' -> append("\\t"); '\r' -> append("\\r")
        else -> if (c < ' ') append(String.format("\\u%04x", c.code)) else append(c)
    }
    append('"')
}

private fun render(v: Any?): String = when (v) {
    null -> "null"
    is String -> quote(v)
    is JSONObject, is JSONArray, is Number, is Boolean -> v.toString()
    else -> quote(v.toString())
}

private class Parser(val s: String) {
    var i = 0
    fun ws() { while (i < s.length && s[i].isWhitespace()) i++ }
    fun value(): Any? {
        ws()
        if (i >= s.length) throw JSONException("end of input")
        return when (s[i]) {
            '{' -> obj()
            '[' -> arr()
            '"' -> str()
            't' -> { i += 4; true }
            'f' -> { i += 5; false }
            'n' -> { i += 4; null }
            else -> num()
        }
    }
    fun obj(): JSONObject {
        val o = JSONObject(); i++; ws()
        if (s[i] == '}') { i++; return o }
        while (true) {
            ws(); val k = str(); ws()
            if (s[i] != ':') throw JSONException("expected : at $i"); i++
            o.map[k] = value(); ws()
            when (s[i]) { ',' -> i++; '}' -> { i++; return o }; else -> throw JSONException("expected , or } at $i") }
        }
    }
    fun arr(): JSONArray {
        val a = JSONArray(); i++; ws()
        if (s[i] == ']') { i++; return a }
        while (true) {
            a.list.add(value()); ws()
            when (s[i]) { ',' -> i++; ']' -> { i++; return a }; else -> throw JSONException("expected , or ] at $i") }
        }
    }
    fun str(): String {
        if (s[i] != '"') throw JSONException("expected string at $i")
        i++
        val sb = StringBuilder()
        while (s[i] != '"') {
            if (s[i] == '\\') {
                i++
                when (s[i]) {
                    'n' -> sb.append('\n'); 't' -> sb.append('\t'); 'r' -> sb.append('\r')
                    'u' -> { sb.append(s.substring(i + 1, i + 5).toInt(16).toChar()); i += 4 }
                    else -> sb.append(s[i])
                }
            } else sb.append(s[i])
            i++
        }
        i++
        return sb.toString()
    }
    fun num(): Number {
        val st = i
        while (i < s.length && (s[i].isDigit() || s[i] in "+-.eE")) i++
        val t = s.substring(st, i)
        return t.toLongOrNull() ?: t.toDouble()
    }
}
