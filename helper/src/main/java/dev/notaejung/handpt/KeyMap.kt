package dev.notaejung.handpt

/**
 * 키 표: 시계가 보내는 제스처 번호 → PC에 보낼 블루투스 키보드 신호.
 *
 * HID(Human Interface Device): 키보드처럼 "키를 눌렀다"는 신호를 보내는 블루투스 규격.
 * 보고서 1번(키보드) 8바이트: [조합키, 0, 키1..키6]
 *
 * 제스처 번호는 시계 앱(src/c/gesture.h 의 GestureId, main.c 의 MSG_SELECT)과 같아야 함.
 */
object KeyMap {
    const val REPORT_KEYBOARD = 1
    const val REPORT_MOUSE = 2      // 마우스: 4바이트 [버튼, 가로 이동, 세로 이동, 스크롤]

    // 마우스 버튼 비트
    const val MOUSE_LEFT = 1
    const val MOUSE_RIGHT = 2

    /** 마우스 보고서 4바이트 만들기 (이동·스크롤은 −127~127로 잘림) */
    fun mouseReport(buttons: Int, dx: Int, dy: Int, wheel: Int): ByteArray {
        fun c(v: Int) = v.coerceIn(-127, 127).toByte()
        return byteArrayOf(buttons.toByte(), c(dx), c(dy), c(wheel))
    }

    // 시계 → 폰 제스처 번호
    const val LEFT = 0
    const val RIGHT = 1
    const val UP = 2
    const val DOWN = 3
    const val SELECT = 4

    /** 한 키의 신호: 누를 때 바이트, 뗄 때 바이트, 화면 이름 */
    class Key(val press: ByteArray, val release: ByteArray, val label: String)

    // 키보드 키 (HID 키보드 사용 번호)
    private fun kb(code: Int, label: String) =
        Key(byteArrayOf(0, 0, code.toByte(), 0, 0, 0, 0, 0), ByteArray(8), label)

    private val table: Map<Int, Key> = linkedMapOf(
        LEFT to kb(0x50, "← 왼쪽"),      // 파워포인트: 이전 슬라이드
        RIGHT to kb(0x4F, "→ 오른쪽"),   // 파워포인트: 다음 슬라이드
        UP to kb(0x52, "↑ 위"),
        DOWN to kb(0x51, "↓ 아래"),
        SELECT to kb(0x28, "Enter"),     // 선택 (시계 위 버튼)
    )

    fun of(id: Int): Key? = table[id]

    val allIds: Set<Int> get() = table.keys

    /**
     * PC에 알려 줄 "나는 이런 신호를 보내는 장치" 설명서 (HID 보고서 설명자).
     * 보고서 1번 = 표준 키보드 (조합키 8개 + 키 6개), 보고서 2번 = 마우스 (버튼 3개 + 가로·세로·스크롤)
     * (TV 리모컨 도우미에서 PC 연결이 확인된 마우스 설명서와 같은 모양)
     */
    val DESCRIPTOR: ByteArray = intArrayOf(
        0x05, 0x01,       // Usage Page (Generic Desktop)
        0x09, 0x06,       // Usage (Keyboard)
        0xA1, 0x01,       // Collection (Application)
        0x85, 0x01,       //   Report ID 1
        0x05, 0x07,       //   Usage Page (Keyboard)
        0x19, 0xE0,       //   Usage Minimum (Left Ctrl)
        0x29, 0xE7,       //   Usage Maximum (Right GUI)
        0x15, 0x00,       //   Logical Minimum 0
        0x25, 0x01,       //   Logical Maximum 1
        0x75, 0x01,       //   Report Size 1
        0x95, 0x08,       //   Report Count 8   → 조합키 1바이트
        0x81, 0x02,       //   Input (Data, Var, Abs)
        0x95, 0x01,       //   Report Count 1
        0x75, 0x08,       //   Report Size 8    → 예약 1바이트
        0x81, 0x01,       //   Input (Const)
        0x95, 0x06,       //   Report Count 6
        0x75, 0x08,       //   Report Size 8    → 키 6바이트
        0x15, 0x00,       //   Logical Minimum 0
        0x25, 0x65,       //   Logical Maximum 101
        0x05, 0x07,       //   Usage Page (Keyboard)
        0x19, 0x00,       //   Usage Minimum 0
        0x29, 0x65,       //   Usage Maximum 101
        0x81, 0x00,       //   Input (Data, Array)
        0xC0,             // End Collection
        // --- 보고서 2번: 마우스 ---
        0x05, 0x01,       // Usage Page (Generic Desktop)
        0x09, 0x02,       // Usage (Mouse)
        0xA1, 0x01,       // Collection (Application)
        0x85, 0x02,       //   Report ID 2
        0x09, 0x01,       //   Usage (Pointer)
        0xA1, 0x00,       //   Collection (Physical)
        0x05, 0x09,       //     Usage Page (Button)
        0x19, 0x01,       //     Usage Minimum (1)
        0x29, 0x03,       //     Usage Maximum (3)
        0x15, 0x00,       //     Logical Minimum 0
        0x25, 0x01,       //     Logical Maximum 1
        0x95, 0x03,       //     Report Count 3
        0x75, 0x01,       //     Report Size 1   → 버튼 3비트
        0x81, 0x02,       //     Input (Data, Var, Abs)
        0x95, 0x01,       //     Report Count 1
        0x75, 0x05,       //     Report Size 5   → 나머지 5비트 채움
        0x81, 0x01,       //     Input (Const)
        0x05, 0x01,       //     Usage Page (Generic Desktop)
        0x09, 0x30,       //     Usage (X)
        0x09, 0x31,       //     Usage (Y)
        0x09, 0x38,       //     Usage (Wheel)
        0x15, 0x81,       //     Logical Minimum −127
        0x25, 0x7F,       //     Logical Maximum 127
        0x75, 0x08,       //     Report Size 8
        0x95, 0x03,       //     Report Count 3  → 가로·세로·스크롤 각 1바이트
        0x81, 0x06,       //     Input (Data, Var, Rel)
        0xC0,             //   End Collection
        0xC0,             // End Collection
    ).map { it.toByte() }.toByteArray()
}
