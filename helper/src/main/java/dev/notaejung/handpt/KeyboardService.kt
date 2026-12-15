package dev.notaejung.handpt

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.bluetooth.BluetoothDevice
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder

/**
 * 키보드를 켜 두는 서비스 (상단에 "Hand PT 켜짐" 알림이 계속 보임).
 * 폰이 블루투스 키보드로 등록된 상태를 앱 화면이 닫혀도 유지하기 위해 필요함.
 */
class KeyboardService : Service() {

    companion object {
        private const val CHANNEL = "keyboard"
        private const val NOTI_ID = 1
        @Volatile var running = false; private set

        fun start(ctx: Context) {
            ctx.startForegroundService(Intent(ctx, KeyboardService::class.java))
        }

        fun stop(ctx: Context) {
            ctx.stopService(Intent(ctx, KeyboardService::class.java))
        }
    }

    // 상태가 바뀌면 알림 글도 바꿈
    private val onChange: () -> Unit = { updateNotification() }

    // 짝짓기·블루투스 접속 소식 받기 (기록 남기기 + 짝짓기 끝나면 폰에서 연결 시도)
    private val btReceiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context, intent: Intent) = HidKeyboard.onBluetoothEvent(c, intent)
    }

    override fun onCreate() {
        super.onCreate()
        val nm = getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(
            NotificationChannel(CHANNEL, "Hand PT 키보드 상태", NotificationManager.IMPORTANCE_LOW)
        )
        val n = buildNotification()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            startForeground(NOTI_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE)
        } else {
            startForeground(NOTI_ID, n)
        }
        running = true
        HidKeyboard.addListener(onChange)
        HidKeyboard.start(this)
        WatchBridge.listenForStatus(this)
        val filter = IntentFilter().apply {
            addAction(BluetoothDevice.ACTION_BOND_STATE_CHANGED)
            addAction(BluetoothDevice.ACTION_ACL_CONNECTED)
            addAction(BluetoothDevice.ACTION_ACL_DISCONNECTED)
        }
        // 안드로이드 13 이상은 "다른 앱에서 보내는 소식은 안 받음" 표시가 필요 (시스템 소식은 그대로 받음)
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(btReceiver, filter, RECEIVER_NOT_EXPORTED)
        else registerReceiver(btReceiver, filter)
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        HidKeyboard.start(this)   // 블루투스를 나중에 켠 경우 다시 시도
        return START_STICKY
    }

    override fun onDestroy() {
        runCatching { unregisterReceiver(btReceiver) }
        HidKeyboard.removeListener(onChange)
        HidKeyboard.stop(this)
        running = false
        super.onDestroy()
    }

    override fun onBind(intent: Intent?): IBinder? = null

    private fun statusText(): String = when (HidKeyboard.status) {
        HidKeyboard.Status.CONNECTED -> "PC 연결됨: ${HidKeyboard.hostName}"
        HidKeyboard.Status.WAITING -> "PC 연결 기다리는 중"
        HidKeyboard.Status.NOT_READY -> "준비 중 (블루투스 확인)"
        HidKeyboard.Status.OFF -> "꺼짐"
    }

    private fun buildNotification(): Notification {
        val open = PendingIntent.getActivity(
            this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE
        )
        return Notification.Builder(this, CHANNEL)
            .setSmallIcon(R.drawable.ic_hand_fg)
            .setContentTitle("Hand PT 켜짐")
            .setContentText(statusText())
            .setContentIntent(open)
            .setOngoing(true)
            .build()
    }

    private fun updateNotification() {
        if (!running) return
        getSystemService(NotificationManager::class.java).notify(NOTI_ID, buildNotification())
    }
}
