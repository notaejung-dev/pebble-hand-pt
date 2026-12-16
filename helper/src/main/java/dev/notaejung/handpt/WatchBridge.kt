package dev.notaejung.handpt

import android.content.Context
import android.util.Log
import io.rebble.pebblekit2.client.DefaultPebbleSender
import io.rebble.pebblekit2.common.model.PebbleDictionaryItem
import io.rebble.pebblekit2.common.model.TransmissionResult
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import java.util.UUID

/**
 * 시계 "Hand PT" 앱으로 PC 연결 상태와 내 기준을 보내는 쪽.
 * 키 번호 약속은 시계 package.json 의 messageKeys 와 같음:
 *   CMD=6 (시계→폰 1=인사), GESTURE=7 (시계→폰 제스처 번호)
 *   STATUS=8, NAME=9 (폰→시계 상태)
 *   TPL_COUNT=10, TPL_LABEL=11, TPL_DATA=12 (폰→시계 내 기준)
 *   CAL_LABEL=13, CAL_DATA=14 (시계→폰 제스처 보정으로 새로 등록한 기준)
 *   MOUSE_DX=15, MOUSE_DY=16, MOUSE_BTN=17 (시계→폰 에어 마우스: 0.1초 이동량, 클릭 1왼쪽 2오른쪽)
 */
object WatchBridge {
    val APP_UUID: UUID = UUID.fromString("40d1d663-2321-4bcc-9852-2ea154df2045")

    const val K_CMD = 6u
    const val K_GESTURE = 7u
    private const val K_STATUS = 8u   // 0=도우미 꺼짐, 1=PC 연결됨, 2=PC 연결 안 됨, 3=블루투스 문제
    private const val K_NAME = 9u     // PC 이름 또는 짧은 안내
    private const val K_TPL_COUNT = 10u
    private const val K_TPL_LABEL = 11u
    private const val K_TPL_DATA = 12u
    const val K_CAL_LABEL = 13u
    const val K_CAL_DATA = 14u
    const val K_MOUSE_DX = 15u
    const val K_MOUSE_DY = 16u
    const val K_MOUSE_BTN = 17u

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

    /**
     * 내 기준을 모두 시계로 보냄: 먼저 개수(시계가 비우고 새로 받음), 그다음 하나씩.
     * 시계 앱이 닫히는 등으로 하나라도 실패하면 거기서 멈춤.
     */
    fun sendTemplates(ctx: Context) {
        val list = TemplateStore.all(ctx)
        scope.launch {
            lock.withLock {
                val s = sender(ctx)
                fun ok(r: Map<*, TransmissionResult>?) = r != null && r.values.all { it is TransmissionResult.Success }
                val first = runCatching {
                    s.sendDataToPebble(APP_UUID, mapOf(K_TPL_COUNT to PebbleDictionaryItem.Int32(list.size)))
                }.getOrNull()
                if (!ok(first)) { Log.i(HidKeyboard.TAG, "templates: count send failed $first"); return@withLock }
                var sent = 0
                for (t in list) {
                    val r = runCatching {
                        s.sendDataToPebble(APP_UUID, mapOf(
                            K_TPL_LABEL to PebbleDictionaryItem.UInt8(t.label.toUByte()),
                            K_TPL_DATA to PebbleDictionaryItem.Bytes(TemplateCodec.toBytes(t.values)),
                        ))
                    }.getOrNull()
                    if (!ok(r)) break
                    sent++
                }
                HidKeyboard.log("시계로 내 기준 보냄: $sent/${list.size}개")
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
