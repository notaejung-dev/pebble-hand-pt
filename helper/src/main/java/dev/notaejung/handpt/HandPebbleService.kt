package dev.notaejung.handpt

import io.rebble.pebblekit2.client.BasePebbleListenerService
import io.rebble.pebblekit2.common.model.PebbleDictionary
import io.rebble.pebblekit2.common.model.ReceiveResult
import io.rebble.pebblekit2.common.model.WatchIdentifier
import java.util.UUID

/**
 * 시계 "Hand PT" 앱에서 오는 메시지를 받는 서비스.
 *  - CMD 1(인사): 시계 LIVE 화면이 막 열림 → 지금 PC 연결 상태를 보내 줌
 *  - GESTURE n: 제스처(0 왼쪽, 1 오른쪽, 2 위, 3 아래) 또는 선택(4) → PC에 방향키·Enter 보냄
 *  - CAP_ID/LABEL/CHUNK_INDEX/CHUNK_TOTAL/DATA: 기록 조각 → 모아서 CSV 로 저장
 */
class HandPebbleService : BasePebbleListenerService() {

    // 숫자 값 꺼내기 (시계가 보낸 크기에 상관없이)
    private fun num(data: PebbleDictionary, key: UInt): Long? =
        (data[key]?.value as? Number)?.toLong()
            ?: data[key]?.value?.toString()?.toLongOrNull()

    // 글 꺼내기
    private fun text(data: PebbleDictionary, key: UInt): String? = data[key]?.value?.toString()

    // 바이트 값 꺼내기
    @OptIn(ExperimentalUnsignedTypes::class)
    private fun bytes(data: PebbleDictionary, key: UInt): ByteArray? = when (val v = data[key]?.value) {
        is ByteArray -> v
        is UByteArray -> v.asByteArray()
        else -> null
    }

    override suspend fun onMessageReceived(
        watchappUUID: UUID,
        data: PebbleDictionary,
        watch: WatchIdentifier,
    ): ReceiveResult {
        if (watchappUUID != WatchBridge.APP_UUID) return ReceiveResult.Nack
        WatchBridge.watchAppOpen = true
        val ctx = applicationContext

        // 기록 조각
        val capId = num(data, WatchBridge.K_CAP_ID)
        val chunk = bytes(data, WatchBridge.K_DATA)
        if (capId != null && chunk != null) {
            CaptureStore.addChunk(
                ctx, capId,
                text(data, WatchBridge.K_LABEL) ?: "?",
                num(data, WatchBridge.K_CHUNK_INDEX)?.toInt() ?: 0,
                num(data, WatchBridge.K_CHUNK_TOTAL)?.toInt() ?: 1,
                chunk,
            )
            return ReceiveResult.Ack
        }

        // 키보드 서비스가 꺼져 있으면 켜 보기 (안드로이드가 막으면 시계에 "도우미에서 켜기" 표시)
        if (!KeyboardService.running) runCatching { KeyboardService.start(ctx) }
        WatchBridge.listenForStatus(ctx)

        if (num(data, WatchBridge.K_CMD) == 1L) WatchBridge.sendStatus(ctx, force = true)   // 인사

        num(data, WatchBridge.K_GESTURE)?.toInt()?.let { id ->
            HidKeyboard.press(id) { ok, msg ->
                if (!ok) WatchBridge.sendStatus(ctx, force = true, note = msg)   // 실패 이유 표시
                else WatchBridge.sendStatus(ctx)                                  // 상태가 바뀌었으면만
            }
        }
        return ReceiveResult.Ack
    }

    override fun onAppOpened(watchappUUID: UUID, watch: WatchIdentifier) {
        if (watchappUUID == WatchBridge.APP_UUID) WatchBridge.watchAppOpen = true
    }

    override fun onAppClosed(watchappUUID: UUID, watch: WatchIdentifier) {
        if (watchappUUID == WatchBridge.APP_UUID) WatchBridge.watchAppOpen = false
    }
}
