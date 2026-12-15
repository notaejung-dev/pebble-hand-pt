package dev.notaejung.handpt

import android.content.Context
import android.util.Log
import io.rebble.pebblekit2.client.DefaultPebbleSender
import io.rebble.pebblekit2.common.model.PebbleDictionaryItem
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import java.util.UUID

/**
 * 시계 "Hand PT" 앱으로 PC 연결 상태를 보내는 쪽.
 * 키 번호 약속은 시계 package.json 의 messageKeys 와 같음:
 *   CAP_ID=1, LABEL=2, CHUNK_INDEX=3, CHUNK_TOTAL=4, DATA=5 (시계→폰 기록)
 *   CMD=6 (시계→폰 1=인사), GESTURE=7 (시계→폰 제스처 번호)
 *   STATUS=8, NAME=9 (폰→시계 상태)
 */
object WatchBridge {
    val APP_UUID: UUID = UUID.fromString("40d1d663-2321-4bcc-9852-2ea154df2045")

    const val K_CAP_ID = 1u
    const val K_LABEL = 2u
    const val K_CHUNK_INDEX = 3u
    const val K_CHUNK_TOTAL = 4u
    const val K_DATA = 5u
    const val K_CMD = 6u
    const val K_GESTURE = 7u
    private const val K_STATUS = 8u   // 0=도우미 꺼짐, 1=PC 연결됨, 2=PC 연결 안 됨, 3=블루투스 문제
    private const val K_NAME = 9u     // PC 이름 또는 짧은 안내

    @Volatile var watchAppOpen = false

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val lock = Mutex()
    private var sender: DefaultPebbleSender? = null
    private var listening = false
    private var lastSent: Pair<Int, String>? = null

    private fun sender(ctx: Context): DefaultPebbleSender =
        sender ?: DefaultPebbleSender(ctx.applicationContext).also { sender = it }

    // 폰 상태 → 시계 상태 번호와 글
    private fun current(): Pair<Int, String> = when (HidKeyboard.status) {
        HidKeyboard.Status.CONNECTED -> 1 to "PC: ${HidKeyboard.hostName}"
        HidKeyboard.Status.WAITING -> 2 to "PC 연결 안 됨"
        HidKeyboard.Status.NOT_READY -> 3 to "폰 블루투스 확인"
        HidKeyboard.Status.OFF -> 0 to "도우미에서 켜기"
    }

    /** 지금 상태를 시계로 보냄 (force=false 면 바뀌었을 때만) */
    fun sendStatus(ctx: Context, force: Boolean = false, note: String? = null) {
        val (st, name) = current()
        val text = note ?: name
        if (!force && lastSent == st to text) return
        lastSent = st to text
        scope.launch {
            lock.withLock {
                val r = runCatching {
                    sender(ctx).sendDataToPebble(APP_UUID, mapOf(
                        K_STATUS to PebbleDictionaryItem.UInt8(st.toUByte()),
                        K_NAME to PebbleDictionaryItem.Text(text.take(20))   // 한글 20자 = 60바이트 (시계 쪽 칸에 맞춤),
                    ))
                }.getOrNull()
                Log.i(HidKeyboard.TAG, "watch status $st/$text -> $r")
            }
        }
    }

    /** 키보드 상태가 바뀔 때마다 (시계 앱이 열려 있으면) 시계에 알려 줌 */
    fun listenForStatus(ctx: Context) {
        if (listening) return
        listening = true
        val app = ctx.applicationContext
        HidKeyboard.addListener { if (watchAppOpen) sendStatus(app) }
    }
}
