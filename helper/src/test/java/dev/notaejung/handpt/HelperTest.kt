package dev.notaejung.handpt

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Test

/** 키 표와 기록 변환 자동 검사 (블루투스·시계 없이 확인할 수 있는 부분) */
class HelperTest {

    @Test fun allWatchGesturesHaveKeys() {
        // 시계 제스처 0~3 (LEFT, RIGHT, UP, DOWN) + 선택 4
        for (id in 0..4) assertNotNull("제스처 $id 키 없음", KeyMap.of(id))
        assertEquals(5, KeyMap.allIds.size)
    }

    @Test fun keyCodes() {
        // HID 키보드 번호: → 0x4F, ← 0x50, ↓ 0x51, ↑ 0x52, Enter 0x28 (세 번째 바이트)
        assertEquals(0x50.toByte(), KeyMap.of(KeyMap.LEFT)!!.press[2])
        assertEquals(0x4F.toByte(), KeyMap.of(KeyMap.RIGHT)!!.press[2])
        assertEquals(0x52.toByte(), KeyMap.of(KeyMap.UP)!!.press[2])
        assertEquals(0x51.toByte(), KeyMap.of(KeyMap.DOWN)!!.press[2])
        assertEquals(0x28.toByte(), KeyMap.of(KeyMap.SELECT)!!.press[2])
        for (id in KeyMap.allIds) {
            assertEquals(8, KeyMap.of(id)!!.press.size)
            assertArrayEquals("뗌은 모두 0", ByteArray(8), KeyMap.of(id)!!.release)
        }
    }

    @Test fun descriptorIsBalanced() {
        // 묶음 시작(0xA1)과 끝(0xC0) 짝, 보고서 번호 1
        val d = KeyMap.DESCRIPTOR.map { it.toInt() and 0xFF }
        var i = 0; var depth = 0; val ids = mutableListOf<Int>()
        while (i < d.size) {
            val prefix = d[i]
            val len = when (prefix and 0x03) { 0 -> 0; 1 -> 1; 2 -> 2; else -> 4 }
            if (prefix == 0xA1) depth++
            if (prefix == 0xC0) depth--
            if (prefix == 0x85) ids += d[i + 1]
            i += 1 + len
        }
        assertEquals(0, depth)
        assertEquals(listOf(1, 2), ids)
    }

    @Test fun mouseReportClamps() {
        // [버튼, 가로, 세로, 스크롤], 이동은 −127~127로 잘림
        assertArrayEquals(byteArrayOf(1, 127, -127, 0), KeyMap.mouseReport(KeyMap.MOUSE_LEFT, 500, -500, 0))
        assertArrayEquals(byteArrayOf(0, 5, -3, 0), KeyMap.mouseReport(0, 5, -3, 0))
    }

    @Test fun templateBytesRoundTrip() {
        // 시계가 보내는 모양: int16 150개, 낮은 바이트 먼저 (1000, -1000, -32768, 0, 1, -1, ...)
        val v = IntArray(TemplateCodec.VALUES) { i -> listOf(1000, -1000, -32768, 0, 1, -1, 32767)[i % 7] }
        val b = TemplateCodec.toBytes(v)
        assertEquals(300, b.size)
        assertEquals(0xE8.toByte(), b[0]); assertEquals(0x03.toByte(), b[1])     // 1000 = 0x03E8
        assertArrayEquals(v, TemplateCodec.fromBytes(b))
        assertEquals(null, TemplateCodec.fromBytes(ByteArray(10)))                // 크기가 틀리면 거부
    }

    @Test fun templateLineRoundTrip() {
        val t = Template(2, "2026-12-15T23:00:00", IntArray(TemplateCodec.VALUES) { it - 75 })
        val back = TemplateCodec.parseLine(TemplateCodec.toLine(t))!!
        assertEquals(2, back.label)
        assertEquals("2026-12-15T23:00:00", back.time)
        assertArrayEquals(t.values, back.values)
        assertEquals(null, TemplateCodec.parseLine("# 설명 줄"))
    }

    @Test fun keepNewestPerLabel() {
        // 왼쪽 20개 + 위 3개 → 왼쪽은 마지막 15개만, 위는 3개 그대로, 순서 유지
        val list = (0 until 20).map { Template(0, "L$it", IntArray(1)) } + (0 until 3).map { Template(2, "U$it", IntArray(1)) }
        val kept = TemplateCodec.keepNewest(list, 15)
        assertEquals(18, kept.size)
        assertEquals("L5", kept.first().time)
        assertEquals(listOf("U0", "U1", "U2"), kept.filter { it.label == 2 }.map { it.time })
    }
}
