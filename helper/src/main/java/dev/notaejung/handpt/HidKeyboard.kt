package dev.notaejung.handpt

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothHidDevice
import android.bluetooth.BluetoothHidDeviceAppSdpSettings
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.content.Context
import android.util.Log
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.util.concurrent.Executors

/**
 * 폰을 "블루투스 키보드"로 보이게 하고, PC에 키 신호를 보내는 부분.
 * (TV 리모컨 도우미의 HidRemote 를 키보드만 남겨 옮김)
 * - start(): 블루투스 HID 장치로 등록 (KeyboardService 가 켜질 때)
 * - press(): 키 하나 누르고 떼기. PC와 끊겨 있으면 저장된 PC에 먼저 다시 연결
 */
@SuppressLint("MissingPermission")   // 권한은 MainActivity 에서 미리 받음
object HidKeyboard {
    const val TAG = "HandPT"
    private const val PREFS = "handpt"
    private const val PREF_HOST = "host_address"

    // 화면·시계에 보여 줄 상태
    enum class Status { OFF, NOT_READY, WAITING, CONNECTED }

    @Volatile var status = Status.OFF; private set
    @Volatile var hostName = ""; private set        // 연결된(또는 저장된) PC 이름

    private var appCtx: Context? = null
    private var proxy: BluetoothHidDevice? = null
    @Volatile private var starting = false   // 등록 진행 중 (두 번 등록하지 않게)
    @Volatile private var host: BluetoothDevice? = null      // 지금 연결된 PC
    private val executor = Executors.newSingleThreadExecutor()

    // 키는 하나씩 차례로 (누르고 떼는 순서가 섞이지 않게)
    @OptIn(ExperimentalCoroutinesApi::class)
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO.limitedParallelism(1))

    // 상태가 바뀌면 알려 줄 곳 (화면, 시계, 알림)
    private val listeners = mutableSetOf<() -> Unit>()
    fun addListener(l: () -> Unit) { synchronized(listeners) { listeners += l } }
    fun removeListener(l: () -> Unit) { synchronized(listeners) { listeners -= l } }
    private fun changed() {
        val ls = synchronized(listeners) { listeners.toList() }
        ls.forEach { runCatching { it() } }
    }

    // 최근 기록 (시각 + 내용, 최대 20줄) — 연결이 어디서 막히는지 보기 위함
    private val history = ArrayDeque<String>()
    fun historyText(): String = synchronized(history) { history.joinToString("\n") }

    fun log(msg: String) {
        Log.i(TAG, msg)
        val t = java.text.SimpleDateFormat("HH:mm:ss", java.util.Locale.KOREA).format(java.util.Date())
        synchronized(history) {
            history.addFirst("$t  $msg")
            while (history.size > 20) history.removeLast()
        }
        changed()
    }

    // 연결 상태 번호 → 글
    private fun stateName(s: Int) = when (s) {
        BluetoothProfile.STATE_CONNECTED -> "연결됨"
        BluetoothProfile.STATE_CONNECTING -> "연결 중"
        BluetoothProfile.STATE_DISCONNECTING -> "끊는 중"
        else -> "끊김"
    }

    /**
     * 블루투스 짝짓기·연결 소식 (KeyboardService 가 받아서 넘겨 줌).
     * 짝짓기가 끝나면 폰이 먼저 PC에 키보드 연결을 검 (PC가 연결을 기다리다 포기하는 경우 대비)
     */
    fun onBluetoothEvent(ctx: Context, intent: android.content.Intent) {
        val dev: BluetoothDevice = (if (android.os.Build.VERSION.SDK_INT >= 33)
            intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE, BluetoothDevice::class.java)
        else @Suppress("DEPRECATION") intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE)) ?: return
        val name = runCatching { dev.name }.getOrNull() ?: dev.address
        when (intent.action) {
            BluetoothDevice.ACTION_BOND_STATE_CHANGED -> {
                val st = intent.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, BluetoothDevice.BOND_NONE)
                when (st) {
                    BluetoothDevice.BOND_BONDING -> log("짝짓기 시작: $name")
                    BluetoothDevice.BOND_NONE -> log("짝짓기 실패/해제: $name")
                    BluetoothDevice.BOND_BONDED -> {
                        log("짝짓기 완료: $name → 1.5초 뒤 폰에서 키보드 연결 시도")
                        saveHost(ctx, dev.address)
                        scope.launch {
                            delay(1500)
                            if (host == null) {
                                val ok = proxy?.connect(dev) ?: false
                                log(if (ok) "폰에서 연결 요청 보냄" else "폰에서 연결 요청 실패 (키보드 꺼짐?)")
                            }
                        }
                    }
                }
            }
            BluetoothDevice.ACTION_ACL_CONNECTED -> log("블루투스 접속: $name")
            BluetoothDevice.ACTION_ACL_DISCONNECTED -> log("블루투스 접속 끊김: $name")
        }
    }

    // ---- 저장된 PC ----
    fun savedHost(ctx: Context): String? =
        ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString(PREF_HOST, null)

    fun saveHost(ctx: Context, address: String) {
        ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putString(PREF_HOST, address).apply()
    }

    private fun adapter(ctx: Context) =
        (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter

    // ---- HID 장치 등록 ----

    // PC가 연결·질문할 때 불리는 곳
    private val callback = object : BluetoothHidDevice.Callback() {
        override fun onAppStatusChanged(pluggedDevice: BluetoothDevice?, registered: Boolean) {
            if (registered) {
                status = Status.WAITING
                log("키보드로 등록됨 — PC 연결 기다리는 중")
                // 전에 연결했던 PC가 있으면 이쪽에서 먼저 연결 시도
                val target = pluggedDevice ?: appCtx?.let { c -> savedHost(c)?.let { adapter(c).getRemoteDevice(it) } }
                if (target != null) proxy?.connect(target)
            } else {
                host = null
                status = if (proxy != null) Status.NOT_READY else Status.OFF
                log("키보드 등록이 풀림")
            }
        }

        override fun onConnectionStateChanged(device: BluetoothDevice, state: Int) {
            if (state == BluetoothProfile.STATE_CONNECTING || state == BluetoothProfile.STATE_DISCONNECTING) {
                log("키보드 연결 상태: ${stateName(state)} (${device.name ?: device.address})")
            }
            when (state) {
                BluetoothProfile.STATE_CONNECTED -> {
                    host = device
                    hostName = device.name ?: device.address
                    status = Status.CONNECTED
                    appCtx?.let { saveHost(it, device.address) }   // 다음에 자동으로 다시 연결
                    log("PC 연결됨: $hostName")
                }
                BluetoothProfile.STATE_DISCONNECTED -> {
                    if (host?.address == device.address) host = null
                    if (status == Status.CONNECTED) status = Status.WAITING
                    log("PC 연결 끊김")
                }
            }
        }

        // PC가 "지금 키 상태 알려 줘" 하고 물으면 "아무 키도 안 눌림"으로 답함
        override fun onGetReport(device: BluetoothDevice, type: Byte, id: Byte, bufferSize: Int) {
            val size = if (id.toInt() == KeyMap.REPORT_MOUSE) 4 else 8
            proxy?.replyReport(device, type, id, ByteArray(size))
            log("PC가 키 상태를 물음 (보고서 $id)")
        }

        // PC가 통신 방식을 정함 (0=부트 모드, 1=보고서 모드) — 기록만
        override fun onSetProtocol(device: BluetoothDevice, protocol: Byte) {
            log("PC가 통신 방식 지정: $protocol")
        }

        // PC 쪽에서 짝짓기를 지움
        override fun onVirtualCableUnplug(device: BluetoothDevice) {
            log("PC가 연결을 완전히 해제함")
        }
    }

    /** 블루투스 HID 장치로 등록 시작 (이미 되어 있으면 아무것도 안 함) */
    fun start(ctx: Context) {
        appCtx = ctx.applicationContext
        if (proxy != null || starting) return   // 이미 켜져 있거나 켜는 중
        val ad = adapter(ctx)
        if (ad == null || !ad.isEnabled) {
            status = Status.NOT_READY
            log("폰 블루투스가 꺼져 있어요")
            return
        }
        status = Status.NOT_READY
        starting = true
        ad.getProfileProxy(ctx.applicationContext, object : BluetoothProfile.ServiceListener {
            override fun onServiceConnected(profile: Int, p: BluetoothProfile) {
                val hid = p as BluetoothHidDevice
                starting = false
                if (proxy != null) return   // 이미 등록됨
                proxy = hid
                val sdp = BluetoothHidDeviceAppSdpSettings(
                    "Hand PT", "Pebble hand presenter", "notaejung",
                    BluetoothHidDevice.SUBCLASS1_COMBO, KeyMap.DESCRIPTOR,   // 키보드 + 마우스
                )
                val ok = hid.registerApp(sdp, null, null, executor, callback)
                log(if (ok) "키보드 등록 요청함" else "키보드 등록 실패 (이 폰이 HID 장치 기능을 막았을 수 있음)")
            }

            override fun onServiceDisconnected(profile: Int) {
                starting = false
                proxy = null
                host = null
                status = Status.OFF
                log("블루투스 HID 기능이 꺼짐")
            }
        }, BluetoothProfile.HID_DEVICE)
    }

    /** 등록 해제 (KeyboardService 가 꺼질 때) */
    fun stop(ctx: Context) {
        val p = proxy ?: return
        runCatching { host?.let { p.disconnect(it) } }
        runCatching { p.unregisterApp() }
        runCatching { adapter(ctx).closeProfileProxy(BluetoothProfile.HID_DEVICE, p) }
        proxy = null
        starting = false
        host = null
        status = Status.OFF
        log("키보드 꺼짐")
    }

    /** 목록에서 고른 PC로 연결 (저장해 두고 다음부터 자동 연결) */
    fun connectTo(ctx: Context, address: String) {
        saveHost(ctx, address)
        val p = proxy ?: run { log("먼저 '키보드 켜기'를 누르세요"); return }
        val dev = adapter(ctx).getRemoteDevice(address)
        hostName = dev.name ?: address
        log("연결 시도: $hostName")
        p.connect(dev)
    }

    // 끊겨 있으면 저장된 PC에 다시 연결하고 최대 4초 기다림
    private suspend fun ensureHost(): BluetoothDevice? {
        host?.let { return it }
        val p = proxy ?: return null
        val c = appCtx ?: return null
        val addr = savedHost(c) ?: return null
        p.connect(adapter(c).getRemoteDevice(addr))
        repeat(40) {
            delay(100)
            host?.let { return it }
        }
        return null
    }

    // ---- 마우스 (에어 마우스) ----
    private const val PREF_INV_X = "mouse_invert_x"
    private const val PREF_INV_Y = "mouse_invert_y"

    fun invertX(ctx: Context) = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getBoolean(PREF_INV_X, false)
    fun invertY(ctx: Context) = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getBoolean(PREF_INV_Y, false)
    fun setInvert(ctx: Context, x: Boolean, y: Boolean) {
        ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
            .putBoolean(PREF_INV_X, x).putBoolean(PREF_INV_Y, y).apply()
    }

    @Volatile private var mouseLogAt = 0L

    /**
     * 마우스 이동·클릭 (시계가 0.1초마다 보낸 이동량을 5번에 나눠 부드럽게 움직임).
     * click: 0 없음, 1 왼쪽 클릭, 2 오른쪽 클릭. 가로·세로 뒤집기는 폰 설정을 따름
     */
    fun mouse(dx: Int, dy: Int, click: Int) {
        val c = appCtx
        val tx = if (c != null && invertX(c)) -dx else dx
        val ty = if (c != null && invertY(c)) -dy else dy
        scope.launch {
            val p = proxy ?: return@launch
            val h = ensureHost() ?: run { log("마우스: PC에 연결 안 됨"); return@launch }
            if (tx != 0 || ty != 0) {
                val steps = 5                                   // 0.1초를 20ms씩 5번
                var sentX = 0; var sentY = 0
                for (i in 1..steps) {
                    val nx = tx * i / steps; val ny = ty * i / steps
                    var ax = nx - sentX; var ay = ny - sentY
                    while (ax != 0 || ay != 0) {                // 한 보고서에 ±127까지라 넘치면 쪼갬
                        val cx = ax.coerceIn(-127, 127); val cy = ay.coerceIn(-127, 127)
                        p.sendReport(h, KeyMap.REPORT_MOUSE, KeyMap.mouseReport(0, cx, cy, 0))
                        ax -= cx; ay -= cy
                    }
                    sentX = nx; sentY = ny
                    if (i < steps) delay(18)
                }
                // 이동 기록은 1초에 한 번만 (기록이 넘치지 않게)
                val now = System.currentTimeMillis()
                if (now - mouseLogAt > 1000) { mouseLogAt = now; log("마우스 이동 ($tx, $ty)") }
            }
            val btn = when (click) { 1 -> KeyMap.MOUSE_LEFT; 2 -> KeyMap.MOUSE_RIGHT; else -> 0 }
            if (btn != 0) {
                p.sendReport(h, KeyMap.REPORT_MOUSE, KeyMap.mouseReport(btn, 0, 0, 0))   // 누르고
                delay(30)
                p.sendReport(h, KeyMap.REPORT_MOUSE, KeyMap.mouseReport(0, 0, 0, 0))     // 뗌
                log(if (btn == KeyMap.MOUSE_LEFT) "마우스 왼쪽 클릭" else "마우스 오른쪽 클릭")
            }
        }
    }

    /** 키 하나 누르고 떼기. 결과는 cb(성공 여부, 메시지)로 알려 줌 */
    fun press(id: Int, cb: ((Boolean, String) -> Unit)? = null) {
        val key = KeyMap.of(id) ?: return
        scope.launch {
            val p = proxy
            if (p == null) {
                log("${key.label}: 키보드가 꺼져 있음")
                cb?.invoke(false, "도우미 꺼짐"); return@launch
            }
            val h = ensureHost()
            if (h == null) {
                log("${key.label}: PC에 연결 안 됨")
                cb?.invoke(false, "PC 연결 안 됨"); return@launch
            }
            val ok1 = p.sendReport(h, KeyMap.REPORT_KEYBOARD, key.press)
            delay(40)                                                  // 잠깐 눌렀다가
            val ok2 = p.sendReport(h, KeyMap.REPORT_KEYBOARD, key.release)   // 뗌
            val ok = ok1 && ok2
            log(if (ok) "${key.label} 보냄" else "${key.label} 보내기 실패")
            cb?.invoke(ok, key.label)
        }
    }
}
