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
        assertEquals(listOf(1), ids)
    }

    @Test fun decodeLittleEndianInt16() {
        // 시계가 보내는 모양: x, y, z 각각 int16 낮은 바이트 먼저
        // (1000, -1000, -32768) / (0, 1, -1)
        val b = byteArrayOf(
            0xE8.toByte(), 0x03, 0x18, 0xFC.toByte(), 0x00, 0x80.toByte(),
            0x00, 0x00, 0x01, 0x00, 0xFF.toByte(), 0xFF.toByte(),
        )
        val s = CaptureCodec.decode(b)
        assertEquals(2, s.size)
        assertArrayEquals(intArrayOf(1000, -1000, -32768), s[0])
        assertArrayEquals(intArrayOf(0, 1, -1), s[1])
    }

    @Test fun csvMatchesOldFormat() {
        val lines = CaptureCodec.csvLines(3, "LEFT", "2026-12-15T21:00:00",
            listOf(intArrayOf(1, 2, 3), intArrayOf(-4, -5, -6)))
        assertEquals("id,label,time,i,x,y,z", CaptureCodec.HEADER)
        assertEquals(listOf("3,LEFT,2026-12-15T21:00:00,0,1,2,3", "3,LEFT,2026-12-15T21:00:00,1,-4,-5,-6"), lines)
    }
}
