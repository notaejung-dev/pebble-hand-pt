package dev.notaejung.handpt

import android.content.Context
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** 내 기준 하나: 동작 번호, 등록 시각, 움직임 값 150개(50샘플 × x·y·z) */
data class Template(val label: Int, val time: String, val values: IntArray)

/**
 * 내 기준 변환 (안드로이드 기능 없이 시험할 수 있게 따로 둠).
 * 시계는 움직임 값을 int16(낮은 바이트 먼저) 150개로 보냄 = 300바이트.
 */
object TemplateCodec {
    const val VALUES = 150                    // 50샘플 × 3축 (시계 gesture.h 의 G_WIN × 3)
    const val BYTES = VALUES * 2
    const val MAX_PER_LABEL = 15              // 동작마다 남길 개수 (넘으면 오래된 것부터 지움)

    // 동작 번호 → 이름 (시계 gesture.h 의 GestureId 와 같음)
    val LABEL_NAMES = listOf("왼쪽", "오른쪽", "위", "아래", "평소 손짓")

    /** 바이트 → 숫자 150개 */
    fun fromBytes(b: ByteArray): IntArray? {
        if (b.size != BYTES) return null
        return IntArray(VALUES) { i -> (b[i * 2 + 1].toInt() shl 8) or (b[i * 2].toInt() and 0xFF) }
    }

    /** 숫자 150개 → 바이트 (시계로 보낼 때) */
    fun toBytes(v: IntArray): ByteArray {
        val b = ByteArray(v.size * 2)
        for (i in v.indices) {
            b[i * 2] = (v[i] and 0xFF).toByte()
            b[i * 2 + 1] = ((v[i] shr 8) and 0xFF).toByte()
        }
        return b
    }

    /** 파일 한 줄: "동작번호,시각,값 값 값 ..." */
    fun toLine(t: Template): String = "${t.label},${t.time},${t.values.joinToString(" ")}"

    /** 파일 한 줄 읽기 (모양이 틀리면 null) */
    fun parseLine(line: String): Template? {
        val p = line.split(",")
        if (p.size != 3) return null
        val label = p[0].toIntOrNull() ?: return null
        val vals = p[2].trim().split(" ").mapNotNull { it.toIntOrNull() }
        if (vals.size != VALUES) return null
        return Template(label, p[1], vals.toIntArray())
    }

    /** 동작마다 최근 max 개만 남김 (목록은 오래된 것 → 새것 순서) */
    fun keepNewest(list: List<Template>, max: Int = MAX_PER_LABEL): List<Template> {
        val keep = HashSet<Int>()      // 남길 위치
        list.indices.groupBy { list[it].label }.values.forEach { idx -> keep += idx.takeLast(max) }
        return list.filterIndexed { i, _ -> i in keep }
    }
}

/**
 * 내 기준을 폰에 저장 (앱 안의 files/templates.csv, 한 줄에 하나).
 * 시계 "제스처 보정"에서 하나씩 보내 오고, LIVE 를 켤 때 시계로 다시 보내 줌.
 */
object TemplateStore {
    private const val HEADER = "# 동작번호(0왼쪽 1오른쪽 2위 3아래 4평소손짓),등록시각,움직임값150개(50샘플×x·y·z, mg, 기준자세를 뺀 값)"

    private fun file(ctx: Context) = File(ctx.filesDir, "templates.csv")

    /** 저장된 내 기준 전부 (오래된 것 → 새것) */
    @Synchronized
    fun all(ctx: Context): List<Template> {
        val f = file(ctx)
        if (!f.exists()) return emptyList()
        return f.readLines().filter { !it.startsWith("#") }.mapNotNull { TemplateCodec.parseLine(it) }
    }

    private fun write(ctx: Context, list: List<Template>) {
        file(ctx).writeText((listOf(HEADER) + list.map { TemplateCodec.toLine(it) }).joinToString("\n") + "\n")
    }

    /** 시계에서 온 내 기준 하나 저장 (동작마다 15개 넘으면 오래된 것부터 지움) */
    @Synchronized
    fun add(ctx: Context, label: Int, bytes: ByteArray): Boolean {
        val v = TemplateCodec.fromBytes(bytes) ?: return false
        if (label !in TemplateCodec.LABEL_NAMES.indices) return false
        val time = SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss", Locale.KOREA).format(Date())   // 폰 시간(한국 시간)
        val list = TemplateCodec.keepNewest(all(ctx) + Template(label, time, v))
        write(ctx, list)
        HidKeyboard.log("내 기준 저장: ${TemplateCodec.LABEL_NAMES[label]}")
        return true
    }

    /** 동작별 개수 글 (화면 표시용) */
    fun summary(ctx: Context): String {
        val list = all(ctx)
        return TemplateCodec.LABEL_NAMES.mapIndexed { i, n -> "$n ${list.count { it.label == i }}" }.joinToString(", ")
    }

    /** 공유용 복사본 (files/share/handpt_templates_날짜.csv). 없으면 null */
    fun shareCopy(ctx: Context): File? {
        val f = file(ctx)
        if (!f.exists() || all(ctx).isEmpty()) return null
        val dir = File(ctx.filesDir, "share").apply { mkdirs() }
        dir.listFiles()?.forEach { it.delete() }            // 예전 복사본 정리
        val stamp = SimpleDateFormat("yyyyMMdd_HHmm", Locale.KOREA).format(Date())
        val out = File(dir, "handpt_templates_$stamp.csv")
        f.copyTo(out, overwrite = true)
        return out
    }

    /** 내 기준 모두 지우기 */
    @Synchronized
    fun clear(ctx: Context) {
        file(ctx).delete()
        HidKeyboard.log("내 기준을 모두 지웠어요")
    }
}
