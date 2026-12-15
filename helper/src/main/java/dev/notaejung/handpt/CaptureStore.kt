package dev.notaejung.handpt

import android.content.Context
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * 기록 변환 (안드로이드 기능 없이 시험할 수 있게 따로 둠).
 * 시계는 가속도 값을 [x, y, z] int16(낮은 바이트 먼저) 순서로 보냄.
 */
object CaptureCodec {
    const val HEADER = "id,label,time,i,x,y,z"

    /** 바이트 → [x, y, z] 목록 */
    fun decode(bytes: ByteArray): List<IntArray> {
        val out = ArrayList<IntArray>(bytes.size / 6)
        var i = 0
        while (i + 5 < bytes.size) {
            val s = IntArray(3)
            for (a in 0 until 3) {
                val lo = bytes[i + a * 2].toInt() and 0xFF
                val hi = bytes[i + a * 2 + 1].toInt()          // 부호 있는 위 바이트
                s[a] = (hi shl 8) or lo
            }
            out += s
            i += 6
        }
        return out
    }

    /** 기록 하나 → CSV 줄들 (예전 폰 설정 화면 CSV 와 같은 모양) */
    fun csvLines(id: Int, label: String, time: String, samples: List<IntArray>): List<String> =
        samples.mapIndexed { i, s -> "$id,$label,$time,$i,${s[0]},${s[1]},${s[2]}" }
}

/**
 * 시계가 조각으로 보낸 기록을 모아서 폰에 CSV 파일로 저장.
 * 파일: 앱 안의 files/captures.csv (기록이 다 모이면 한 번에 덧붙임)
 */
object CaptureStore {
    private class Pending(val label: String, val total: Int) {
        val chunks = HashMap<Int, List<IntArray>>()
    }

    private val pending = HashMap<Long, Pending>()
    private const val PREFS = "handpt"
    private const val PREF_NEXT_ID = "next_capture_id"

    private fun file(ctx: Context) = File(ctx.filesDir, "captures.csv")

    /** 저장된 기록 개수 */
    fun count(ctx: Context): Int =
        ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getInt(PREF_NEXT_ID, 1) - 1

    /** 조각 하나 받기. 기록이 다 모이면 저장하고 true */
    @Synchronized
    fun addChunk(ctx: Context, capId: Long, label: String, index: Int, total: Int, data: ByteArray): Boolean {
        // 첫 조각이면 새로 시작 (시계 앱을 다시 켜면 기록 번호가 0부터 다시 시작해서 남은 조각과 섞이지 않게)
        if (index == 0) pending[capId] = Pending(label, total)
        val p = pending.getOrPut(capId) { Pending(label, total) }
        p.chunks[index] = CaptureCodec.decode(data)
        if (p.chunks.size < p.total) return false

        // 다 모임: 순서대로 이어 붙여 저장
        val samples = (0 until p.total).flatMap { p.chunks[it] ?: emptyList() }
        pending.remove(capId)
        val prefs = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        val id = prefs.getInt(PREF_NEXT_ID, 1)
        val time = SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss", Locale.KOREA).format(Date())   // 폰 시간(한국 시간)
        val f = file(ctx)
        if (!f.exists()) f.writeText(CaptureCodec.HEADER + "\n")
        f.appendText(CaptureCodec.csvLines(id, p.label, time, samples).joinToString("\n") + "\n")
        prefs.edit().putInt(PREF_NEXT_ID, id + 1).apply()
        HidKeyboard.log("기록 저장: #$id ${p.label} (${samples.size}샘플)")
        return true
    }

    /** 공유용 복사본 (files/share/handpt_기록_날짜.csv). 기록이 없으면 null */
    fun shareCopy(ctx: Context): File? {
        val f = file(ctx)
        if (!f.exists() || count(ctx) == 0) return null
        val dir = File(ctx.filesDir, "share").apply { mkdirs() }
        dir.listFiles()?.forEach { it.delete() }            // 예전 복사본 정리
        val stamp = SimpleDateFormat("yyyyMMdd_HHmm", Locale.KOREA).format(Date())
        val out = File(dir, "handpt_records_$stamp.csv")
        f.copyTo(out, overwrite = true)
        return out
    }

    /** 기록 모두 지우기 */
    @Synchronized
    fun clear(ctx: Context) {
        file(ctx).delete()
        pending.clear()
        ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putInt(PREF_NEXT_ID, 1).apply()
        HidKeyboard.log("기록을 모두 지웠어요")
    }
}
