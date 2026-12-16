package dev.notaejung.handpt

import android.Manifest
import android.annotation.SuppressLint
import android.app.Activity
import android.app.AlertDialog
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothManager
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.view.Gravity
import android.widget.Button
import android.widget.GridLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import androidx.core.content.FileProvider

/**
 * 첫 화면: 권한 → 키보드 켜기 → PC에서 찾게 하기 → PC 고르기 → 시험 버튼 → 내 기준 보기·공유.
 * 화면은 코드로 직접 만듦 (단순하게). TV 리모컨 도우미 화면을 바탕으로 함.
 */
@SuppressLint("MissingPermission", "SetTextI18n")
class MainActivity : Activity() {

    private lateinit var statusView: TextView
    private lateinit var recordView: TextView
    private lateinit var logView: TextView
    private lateinit var toggleBtn: Button
    private lateinit var invXBtn: Button
    private lateinit var invYBtn: Button
    private val onChange: () -> Unit = { runOnUiThread { refresh() } }

    // 필요한 권한 (안드로이드 12 이상은 블루투스 연결·검색 허용 권한이 따로 있음)
    private fun neededPermissions(): Array<String> {
        val list = mutableListOf<String>()
        if (Build.VERSION.SDK_INT >= 31) {
            list += Manifest.permission.BLUETOOTH_CONNECT     // PC와 연결
            list += Manifest.permission.BLUETOOTH_ADVERTISE   // PC가 폰을 찾을 수 있게
        }
        if (Build.VERSION.SDK_INT >= 33) list += Manifest.permission.POST_NOTIFICATIONS   // "켜짐" 알림
        return list.filter { checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED }.toTypedArray()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val pad = (16 * resources.displayMetrics.density).toInt()
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(pad, pad * 2, pad, pad)
        }

        root.addView(TextView(this).apply { text = "Hand PT 도우미"; textSize = 24f })
        statusView = TextView(this).apply { textSize = 17f; setPadding(0, pad / 2, 0, pad / 2) }
        root.addView(statusView)

        // 1) 권한
        root.addView(button("1. 권한 허용하기") {
            val need = neededPermissions()
            if (need.isEmpty()) toast("권한은 이미 모두 허용됨") else requestPermissions(need, 1)
        })
        // 2) 키보드 켜기/끄기
        toggleBtn = button("2. 키보드 켜기") {
            if (neededPermissions().isNotEmpty()) { toast("먼저 1번 권한을 허용하세요"); return@button }
            if (KeyboardService.running) KeyboardService.stop(this) else KeyboardService.start(this)
            statusView.postDelayed({ refresh() }, 500)
        }
        root.addView(toggleBtn)
        // 3) PC가 폰을 찾을 수 있게 (2분)
        root.addView(button("3. PC에서 이 폰 찾게 하기 (2분)") {
            if (!KeyboardService.running) { toast("먼저 2번 '키보드 켜기'를 누르세요"); return@button }
            startActivity(Intent(BluetoothAdapter.ACTION_REQUEST_DISCOVERABLE)
                .putExtra(BluetoothAdapter.EXTRA_DISCOVERABLE_DURATION, 120))
        })
        // 4) 이미 짝지은 PC 고르기 (다시 연결용)
        root.addView(button("4. 연결할 PC 고르기") { pickHost() })

        // 시험 버튼 (시계 없이 폰에서 바로 PC로)
        root.addView(TextView(this).apply {
            text = "시험 버튼 (폰에서 바로 PC로)"; textSize = 15f; setPadding(0, pad, 0, pad / 4)
        })
        val grid = GridLayout(this).apply { columnCount = 3 }
        // 십자 모양: 빈칸 ↑ 빈칸 / ← Enter → / 빈칸 ↓ 빈칸
        listOf(-1, KeyMap.UP, -1, KeyMap.LEFT, KeyMap.SELECT, KeyMap.RIGHT, -1, KeyMap.DOWN, -1).forEach { id ->
            val v = if (id < 0) TextView(this) else Button(this).apply {
                text = KeyMap.of(id)!!.label
                setOnClickListener { HidKeyboard.press(id) }
            }
            v.layoutParams = GridLayout.LayoutParams(
                GridLayout.spec(GridLayout.UNDEFINED, 1f), GridLayout.spec(GridLayout.UNDEFINED, 1f)
            ).apply { width = 0 }
            grid.addView(v)
        }
        root.addView(grid)

        // 에어 마우스 설정 (커서가 반대로 가면 뒤집기)
        root.addView(TextView(this).apply {
            text = "에어 마우스 (커서가 반대로 가면 뒤집기)"; textSize = 15f; setPadding(0, pad, 0, pad / 4)
        })
        invXBtn = button("") {
            HidKeyboard.setInvert(this, !HidKeyboard.invertX(this), HidKeyboard.invertY(this)); refresh()
        }
        invYBtn = button("") {
            HidKeyboard.setInvert(this, HidKeyboard.invertX(this), !HidKeyboard.invertY(this)); refresh()
        }
        root.addView(invXBtn)
        root.addView(invYBtn)
        root.addView(button("마우스 시험: 오른쪽 아래로 조금 이동") { HidKeyboard.mouse(80, 40, 0) })

        // 내 기준 (시계 '제스처 보정'으로 등록, 동작마다 최근 15개)
        root.addView(TextView(this).apply {
            text = "내 기준 (시계 '제스처 보정'으로 등록)"; textSize = 15f; setPadding(0, pad, 0, pad / 4)
        })
        recordView = TextView(this).apply { textSize = 15f }
        root.addView(recordView)
        root.addView(button("내 기준 CSV 공유하기 (카톡·드라이브 등)") { shareRecords() })
        root.addView(button("내 기준 모두 지우기") {
            AlertDialog.Builder(this)
                .setMessage("내 기준 ${TemplateStore.all(this).size}개를 모두 지울까요? 되돌릴 수 없어요.\n(기본 기준은 시계 앱에 그대로 있어요)")
                .setPositiveButton("지우기") { _, _ -> TemplateStore.clear(this); refresh() }
                .setNegativeButton("취소", null)
                .show()
        })

        // 최근 기록 (길게 눌러 복사 가능)
        logView = TextView(this).apply { textSize = 13f; setPadding(0, pad, 0, 0); setTextIsSelectable(true) }
        root.addView(logView)

        setContentView(ScrollView(this).apply { addView(root) })
    }

    override fun onResume() {
        super.onResume()
        HidKeyboard.addListener(onChange)
        refresh()
    }

    override fun onPause() {
        HidKeyboard.removeListener(onChange)
        super.onPause()
    }

    private fun button(label: String, onClick: () -> Unit) = Button(this).apply {
        text = label
        gravity = Gravity.START or Gravity.CENTER_VERTICAL
        setOnClickListener { onClick() }
    }

    private fun toast(s: String) = android.widget.Toast.makeText(this, s, android.widget.Toast.LENGTH_SHORT).show()

    // 화면 상태 글 새로 고침
    private fun refresh() {
        val perm = if (neededPermissions().isEmpty()) "허용됨" else "필요함"
        val st = when (HidKeyboard.status) {
            HidKeyboard.Status.CONNECTED -> "PC 연결됨 (${HidKeyboard.hostName})"
            HidKeyboard.Status.WAITING -> "키보드 켜짐 — PC 연결 기다리는 중"
            HidKeyboard.Status.NOT_READY -> "준비 중 / 폰 블루투스를 켜 주세요"
            HidKeyboard.Status.OFF -> "키보드 꺼짐"
        }
        val saved = HidKeyboard.savedHost(this) ?: "없음"
        statusView.text = "권한: $perm\n상태: $st\n저장된 PC: $saved"
        toggleBtn.text = if (KeyboardService.running) "2. 키보드 끄기" else "2. 키보드 켜기"
        invXBtn.text = "좌우 뒤집기: " + if (HidKeyboard.invertX(this)) "켜짐" else "꺼짐"
        invYBtn.text = "위아래 뒤집기: " + if (HidKeyboard.invertY(this)) "켜짐" else "꺼짐"
        recordView.text = TemplateStore.summary(this) + "\n(동작마다 최근 ${TemplateCodec.MAX_PER_LABEL}개, LIVE 를 켜면 시계로 보냄)"
        logView.text = "최근 기록 (새 것이 위):\n${HidKeyboard.historyText()}"
    }

    // 폰과 짝지어진 블루투스 기기 목록에서 PC 고르기
    private fun pickHost() {
        if (neededPermissions().isNotEmpty()) { toast("먼저 1번 권한을 허용하세요"); return }
        val ad = (getSystemService(BLUETOOTH_SERVICE) as BluetoothManager).adapter
        val devices = ad?.bondedDevices?.toList().orEmpty()
        if (devices.isEmpty()) { toast("짝지은 기기가 없어요. PC에서 먼저 이 폰을 추가하세요"); return }
        val names = devices.map { "${it.name ?: "이름 없음"}\n${it.address}" }.toTypedArray()
        AlertDialog.Builder(this)
            .setTitle("연결할 PC")
            .setItems(names) { _, i -> HidKeyboard.connectTo(this, devices[i].address) }
            .show()
    }

    // 내 기준 CSV 를 다른 앱(카톡, 드라이브, 메일 등)으로 공유
    private fun shareRecords() {
        val f = TemplateStore.shareCopy(this) ?: run { toast("저장된 내 기준이 없어요"); return }
        val uri = FileProvider.getUriForFile(this, "dev.notaejung.handpt.files", f)
        val send = Intent(Intent.ACTION_SEND)
            .setType("text/csv")
            .putExtra(Intent.EXTRA_STREAM, uri)
            .putExtra(Intent.EXTRA_SUBJECT, f.name)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        startActivity(Intent.createChooser(send, "내 기준 CSV 보내기"))
    }
}
