package com.example.projetocluster

import android.Manifest
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothSocket
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.content.res.ColorStateList
import android.content.pm.ActivityInfo
import android.graphics.Color
import android.os.Build
import android.os.Bundle
import android.widget.Button
import android.widget.ImageView
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity
import androidx.appcompat.app.AlertDialog
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import java.text.NumberFormat
import java.io.IOException
import java.util.Locale
import java.util.UUID
import kotlin.concurrent.thread

class MainActivity : AppCompatActivity() {
    companion object {
        private const val BLUETOOTH_PREFERENCES = "bluetooth_preferences"
        private const val ESP32_ADDRESS_KEY = "esp32_address"
        private const val DEFAULT_ESP32_ADDRESS = "C8:2E:18:F7:C2:C6"
    }

    private val ptBr = Locale.forLanguageTag("pt-BR")
    private val bluetoothAdapter: BluetoothAdapter? by lazy { BluetoothAdapter.getDefaultAdapter() }
    private val bluetoothPreferences by lazy {
        getSharedPreferences(BLUETOOTH_PREFERENCES, Context.MODE_PRIVATE)
    }
    private val sppUuid = UUID.fromString("00001101-0000-1000-8000-00805F9B34FB")

    @Volatile private var activeSocket: BluetoothSocket? = null
    @Volatile private var listening = false
    @Volatile private var lastReceivedLine: String? = null
        private set
    private var lastOdometerKm: Double? = null
    private var odometerResetBaselineKm = 0.0
    private var odometerResetPending = false

    private val discoveredDevices = linkedMapOf<String, BluetoothDevice>()
    private val bluetoothPermissionRequest = 41
    private var pendingBluetoothAction: BluetoothAction? = null
    private var receiverRegistered = false
    private var discovering = false
    private var selectedDevice: BluetoothDevice? = null

    private lateinit var bluetoothIndicator: TextView
    private lateinit var searchButton: Button
    private lateinit var connectButton: Button
    private lateinit var disconnectButton: Button

    private enum class BluetoothAction { SEARCH, CONNECT }

    private val discoveryReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            when (intent.action) {
                BluetoothDevice.ACTION_FOUND -> {
                    val device = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE, BluetoothDevice::class.java)
                    } else {
                        @Suppress("DEPRECATION")
                        intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE)
                    }
                    device?.let(::addDiscoveredDevice)
                }
                BluetoothAdapter.ACTION_DISCOVERY_FINISHED -> {
                    discovering = false
                    runOnUiThread {
                        searchButton.isEnabled = true
                        updateBluetoothIndicator(
                            if (discoveredDevices.isEmpty()) "BT • NENHUM ESP32" else "BT • SELECIONE ESP32",
                            if (discoveredDevices.isEmpty()) Color.rgb(255, 180, 171) else Color.rgb(137, 206, 255)
                        )
                        showDiscoveredDevicePicker()
                    }
                }
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
        WindowCompat.setDecorFitsSystemWindows(window, false)
        setContentView(R.layout.activity_main)

        updateVehicleData(speedKmh = 0f, engineRpm = 0f)
        updateOdometer(0.0)
        updateSignals(left = false, right = false, hazard = false)
        updateEngineTemperature(0f)
        updateFuelLevel(0)
        updateIllumination(0)
        updateHeadlightLevel("desligado")
        updateCruiseControl(enabled = false, targetSpeedKmh = null)
        updateDoorState(open = false)
        updateBrakeState(pressed = false)
        updateMuteState(muted = false)

        bluetoothIndicator = findViewById(R.id.indicadorBt)
        searchButton = findViewById(R.id.btnProcurarEsp32)
        connectButton = findViewById(R.id.btnConectarBt)
        disconnectButton = findViewById(R.id.btnDesconectarBt)
        searchButton.setOnClickListener { requestBluetoothAction(BluetoothAction.SEARCH) }
        connectButton.setOnClickListener { requestBluetoothAction(BluetoothAction.CONNECT) }
        disconnectButton.setOnClickListener { stopReception() }

        if (bluetoothAdapter == null) {
            updateBluetoothIndicator("BT INDISPONÍVEL", Color.rgb(255, 180, 171))
            searchButton.isEnabled = false
            connectButton.isEnabled = false
            disconnectButton.isEnabled = false
        } else {
            updateBluetoothIndicator("BT OFF", Color.rgb(255, 180, 171))
            updateBluetoothButtons()
        }

        hideSystemBars()
    }

    private fun requiredBluetoothPermissions(): Array<String> =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            arrayOf(Manifest.permission.BLUETOOTH_CONNECT, Manifest.permission.BLUETOOTH_SCAN)
        } else {
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)
        }

    private fun hasBluetoothPermissions(): Boolean = requiredBluetoothPermissions().all {
        checkSelfPermission(it) == PackageManager.PERMISSION_GRANTED
    }

    private fun requestBluetoothAction(action: BluetoothAction) {
        if (bluetoothAdapter == null) {
            updateBluetoothIndicator("BT INDISPONÍVEL", Color.rgb(255, 180, 171))
            return
        }
        pendingBluetoothAction = action
        if (!hasBluetoothPermissions()) {
            requestPermissions(requiredBluetoothPermissions(), bluetoothPermissionRequest)
        } else {
            performBluetoothAction(action)
        }
    }

    @Deprecated("Uses the Android runtime-permission callback supported by this app's target SDK")
    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode != bluetoothPermissionRequest) return
        val action = pendingBluetoothAction
        pendingBluetoothAction = null
        if (hasBluetoothPermissions() && action != null) {
            performBluetoothAction(action)
        } else {
            updateBluetoothIndicator("BT • PERMISSÃO NEGADA", Color.rgb(255, 180, 171))
            showMessage("Permita o acesso a dispositivos Bluetooth próximos")
        }
    }

    private fun performBluetoothAction(action: BluetoothAction) {
        try {
            if (bluetoothAdapter?.isEnabled != true) {
                updateBluetoothIndicator("BT DESLIGADO", Color.rgb(255, 180, 171))
                showMessage("Ative o Bluetooth nas configurações do celular")
                return
            }
            when (action) {
                BluetoothAction.SEARCH -> startDiscovery()
                BluetoothAction.CONNECT -> startReception()
            }
        } catch (_: SecurityException) {
            updateBluetoothIndicator("BT • SEM PERMISSÃO", Color.rgb(255, 180, 171))
        }
    }

    private fun startDiscovery() {
        try {
            discoveredDevices.clear()
            selectedDevice = null
            bluetoothAdapter?.bondedDevices.orEmpty().forEach(::addDiscoveredDevice)
            bluetoothAdapter?.getRemoteDevice(savedEsp32Address())?.let(::addDiscoveredDevice)

            if (!receiverRegistered) {
                val filter = IntentFilter().apply {
                    addAction(BluetoothDevice.ACTION_FOUND)
                    addAction(BluetoothAdapter.ACTION_DISCOVERY_FINISHED)
                }
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                    registerReceiver(discoveryReceiver, filter, Context.RECEIVER_NOT_EXPORTED)
                } else {
                    @Suppress("DEPRECATION")
                    registerReceiver(discoveryReceiver, filter)
                }
                receiverRegistered = true
            }

            bluetoothAdapter?.cancelDiscovery()
            if (bluetoothAdapter?.startDiscovery() == true) {
                discovering = true
                searchButton.isEnabled = false
                updateBluetoothIndicator("BT • BUSCANDO ESP32", Color.rgb(137, 206, 255))
            } else {
                discovering = false
                searchButton.isEnabled = true
                updateBluetoothIndicator("BT • BUSCA FALHOU", Color.rgb(255, 180, 171))
                showDiscoveredDevicePicker()
            }
        } catch (_: SecurityException) {
            updateBluetoothIndicator("BT • SEM PERMISSÃO", Color.rgb(255, 180, 171))
        }
    }

    private fun addDiscoveredDevice(device: BluetoothDevice) {
        try {
            discoveredDevices[device.address] = device
        } catch (_: SecurityException) {
            // Access to the address requires BLUETOOTH_CONNECT on recent Android versions.
        }
    }

    private fun showDiscoveredDevicePicker() {
        if (isFinishing || isDestroyed) return
        if (discoveredDevices.isEmpty()) {
            showMessage("Nenhum dispositivo encontrado. Confirme que o ESP32 está ligado e pareado.")
            return
        }
        val allDevices = discoveredDevices.values.sortedBy { safeDeviceName(it).lowercase(ptBr) }
        val esp32Devices = allDevices.filter { safeDeviceName(it).contains("ESP32", ignoreCase = true) }
        val choices = esp32Devices.ifEmpty { allDevices }
        val labels = choices.map { "${safeDeviceName(it)}  •  ${safeDeviceAddress(it)}" }
        AlertDialog.Builder(this)
            .setTitle("Dispositivos Bluetooth encontrados")
            .setItems(labels.toTypedArray()) { _, index ->
                val device = choices[index]
                selectedDevice = device
                bluetoothPreferences.edit()
                    .putString(ESP32_ADDRESS_KEY, device.address)
                    .apply()
                updateBluetoothIndicator("ESP32 SELECIONADO", Color.rgb(137, 206, 255))
                showMessage("${safeDeviceName(device)} selecionado. Toque em Conectar BT para iniciar a recepção.")
            }
            .setNegativeButton("Fechar", null)
            .show()
    }

    /** Connects to the ESP32 RFCOMM/SPP server. */
    private fun startReception() {
        if (listening) return
        if (bluetoothAdapter?.isEnabled != true) {
            updateBluetoothIndicator("BT DESLIGADO", Color.rgb(255, 180, 171))
            return
        }
        if (!hasBluetoothPermissions()) {
            pendingBluetoothAction = BluetoothAction.CONNECT
            requestPermissions(requiredBluetoothPermissions(), bluetoothPermissionRequest)
            return
        }
        val device = try {
            selectedDevice ?: bluetoothAdapter?.getRemoteDevice(savedEsp32Address())
        } catch (_: IllegalArgumentException) {
            updateBluetoothIndicator("BT • ENDEREÇO INVÁLIDO", Color.rgb(255, 180, 171))
            showMessage("O endereço salvo do ESP32 é inválido. Procure e selecione o dispositivo novamente.")
            return
        } catch (_: SecurityException) {
            updateBluetoothIndicator("BT • SEM PERMISSÃO", Color.rgb(255, 180, 171))
            return
        }
        if (device == null) {
            updateBluetoothIndicator("BT • SELECIONE ESP32", Color.rgb(255, 180, 171))
            showMessage("Não foi possível obter o dispositivo ESP32.")
            return
        }
        selectedDevice = device

        try {
            bluetoothAdapter?.cancelDiscovery()
            listening = true
            updateBluetoothButtons()
            updateBluetoothIndicator("BT • CONECTANDO ESP32", Color.rgb(137, 206, 255))

            thread(name = "bluetooth-spp-client") {
                var socket: BluetoothSocket? = null
                var failed = false
                try {
                    val connection = device.createRfcommSocketToServiceRecord(sppUuid)
                    socket = connection
                    activeSocket = connection
                    if (!listening) {
                        connection.close()
                        return@thread
                    }
                    connection.connect()
                    updateBluetoothIndicator("BT • CONECTADO", Color.rgb(78, 222, 163))
                    showMessage("Conectado a ${safeDeviceName(device)}")
                    readIncoming(connection)
                } catch (error: Exception) {
                    if (listening) {
                        failed = true
                        updateBluetoothIndicator("BT • FALHA", Color.rgb(255, 180, 171))
                        showMessage("Falha Bluetooth: ${error.localizedMessage ?: "verifique o ESP32"}")
                    }
                } finally {
                    listening = false
                    try { socket?.close() } catch (_: IOException) { }
                    if (activeSocket === socket) activeSocket = null
                    updateBluetoothButtons()
                    if (!failed) {
                        updateBluetoothIndicator("BT OFF", Color.rgb(255, 180, 171))
                    }
                }
            }
        } catch (error: SecurityException) {
            listening = false
            updateBluetoothButtons()
            updateBluetoothIndicator("BT • SEM PERMISSÃO", Color.rgb(255, 180, 171))
            showMessage("Permissão Bluetooth não concedida")
        }
    }

    private fun readIncoming(socket: BluetoothSocket) {
        val buffer = ByteArray(1024)
        val pending = StringBuilder()
        try {
            val input = socket.inputStream
            while (listening && socket.isConnected) {
                val count = input.read(buffer)
                if (count < 0) break
                for (index in 0 until count) {
                    val character = (buffer[index].toInt() and 0xff).toChar()
                    if (character == '\n' || character == '\r') {
                        if (pending.isNotEmpty()) {
                            val line = pending.toString().trim()
                            pending.clear()
                            if (line.isNotEmpty()) onIncomingLine(line)
                        }
                    } else if (pending.length < 4096) {
                        pending.append(character)
                    }
                }
            }
        } catch (error: Exception) {
            if (listening) updateBluetoothIndicator("BT • CANAL ENCERRADO", Color.rgb(255, 180, 171))
        } finally {
            if (activeSocket === socket) {
                activeSocket = null
                if (listening) updateBluetoothIndicator("BT • AGUARDANDO ESP32", Color.rgb(137, 206, 255))
            }
        }
    }

    private fun onIncomingLine(line: String) {
        lastReceivedLine = line
        val muted = VehicleTelemetry.parseMuteStateCommand(line)
        if (muted != null) {
            updateMuteState(muted)
            return
        }

        if (VehicleTelemetry.isTripResetCommand(line)) {
            val latestOdometerKm = lastOdometerKm
            if (latestOdometerKm == null) {
                odometerResetPending = true
            } else {
                odometerResetBaselineKm = latestOdometerKm
            }
            updateOdometer(0.0)
            updateBluetoothIndicator("BT • TRIP RESETADO", Color.rgb(78, 222, 163))
            return
        }

        val telemetry = VehicleTelemetry.parse(line)
        if (telemetry == null) {
            updateBluetoothIndicator("BT • DADO INVÁLIDO", Color.rgb(255, 180, 171))
            return
        }
        lastOdometerKm = telemetry.odometroKm
        if (odometerResetPending) {
            odometerResetBaselineKm = telemetry.odometroKm
            odometerResetPending = false
        }

        updateSignals(
            left = telemetry.seta == "esquerda",
            right = telemetry.seta == "direita",
            hazard = telemetry.seta == "alerta"
        )
        updateHeadlightLevel(telemetry.farol)
        updateDoorState(telemetry.portaAberta)
        updateVehicleData(telemetry.velocidadeKmh.toFloat(), telemetry.rotacaoRpm.toFloat())
        updateCruiseControl(telemetry.cruiseAtivo, telemetry.velocidadeCruiseKmh.toFloat())
        updateEngineTemperature(telemetry.temperaturaMotorC.toFloat())
        updateOdometer((telemetry.odometroKm - odometerResetBaselineKm).coerceAtLeast(0.0))
        updateFuelLevel(telemetry.combustivelPct)
        updateIllumination(telemetry.iluminacaoPct)
        updateBrakeState(telemetry.freioAcionado)
        updateBluetoothIndicator("BT • DADOS RECEBIDOS", Color.rgb(78, 222, 163))
    }

    private fun stopReception() {
        listening = false
        try { bluetoothAdapter?.cancelDiscovery() } catch (_: SecurityException) { }
        try { activeSocket?.close() } catch (_: IOException) { }
        activeSocket = null
        updateBluetoothIndicator("BT OFF", Color.rgb(255, 180, 171))
        updateBluetoothButtons()
    }

    private fun updateBluetoothButtons() {
        runOnUiThread {
            searchButton.isEnabled = !discovering && !listening
            connectButton.isEnabled = !listening
            disconnectButton.isEnabled = listening || activeSocket != null
        }
    }

    private fun updateBluetoothIndicator(message: String, color: Int) {
        runOnUiThread {
            bluetoothIndicator.text = "ᛒ $message"
            bluetoothIndicator.setTextColor(color)
        }
    }

    private fun safeDeviceName(device: BluetoothDevice): String = try {
        device.name ?: if (device.address.equals(savedEsp32Address(), ignoreCase = true)) {
            "ESP32_Cluster"
        } else {
            "Dispositivo Bluetooth"
        }
    } catch (_: SecurityException) {
        "Dispositivo Bluetooth"
    }

    private fun savedEsp32Address(): String =
        bluetoothPreferences.getString(ESP32_ADDRESS_KEY, DEFAULT_ESP32_ADDRESS)
            ?: DEFAULT_ESP32_ADDRESS

    private fun safeDeviceAddress(device: BluetoothDevice): String = try {
        device.address
    } catch (_: SecurityException) {
        "endereço indisponível"
    }

    override fun onDestroy() {
        discovering = false
        listening = false
        try { bluetoothAdapter?.cancelDiscovery() } catch (_: SecurityException) { }
        try { activeSocket?.close() } catch (_: IOException) { }
        if (receiverRegistered) {
            try { unregisterReceiver(discoveryReceiver) } catch (_: IllegalArgumentException) { }
            receiverRegistered = false
        }
        super.onDestroy()
    }

    /** Atualiza as leituras exibidas; pode receber os valores do projeto futuro. */
    fun updateVehicleData(speedKmh: Float, engineRpm: Float) {
        updateSpeed(speedKmh)
        updateEngineRpm(engineRpm)
    }

    fun updateSpeed(speedKmh: Float) {
        val speed = speedKmh.coerceIn(0f, 240f)
        runOnUiThread {
            findViewById<TextView>(R.id.txtVelocidade).text = "${speed.toInt()} km/h"
            findViewById<ImageView>(R.id.ponteiroVelocidade).rotation = dialRotation(speed, 0f, 240f)
        }
    }

    fun updateEngineRpm(engineRpm: Float) {
        val rpm = engineRpm.coerceIn(0f, 6000f)
        runOnUiThread {
            findViewById<TextView>(R.id.txtRpm).text = "${NumberFormat.getIntegerInstance(ptBr).format(rpm.toInt())} rpm"
            findViewById<ImageView>(R.id.ponteiroRpm).rotation = dialRotation(rpm, 0f, 6000f)
        }
    }

    fun updateOdometer(kilometers: Double) {
        val formatted = NumberFormat.getNumberInstance(ptBr).apply {
            maximumFractionDigits = 1
            minimumFractionDigits = 0
        }.format(kilometers.coerceAtLeast(0.0))
        runOnUiThread { findViewById<TextView>(R.id.txtOdometro).text = "$formatted km" }
    }

    fun updateMuteState(muted: Boolean) {
        runOnUiThread {
            findViewById<TextView>(R.id.indicadorMute).apply {
                text = if (muted) "🔇" else "🔊"
                contentDescription = if (muted) "Som silenciado" else "Som ativado"
            }
        }
    }

    fun updateSignals(left: Boolean, right: Boolean, hazard: Boolean) {
        runOnUiThread {
            findViewById<TextView>(R.id.indicadorSetaEsq).alpha = if (left || hazard) 1f else 0.25f
            findViewById<TextView>(R.id.indicadorSetaDir).alpha = if (right || hazard) 1f else 0.25f
            findViewById<TextView>(R.id.indicadorPiscaAlerta).apply {
                text = if (hazard) "ALERTA: ON" else "ALERTA: OFF"
                setTextColor(if (hazard) Color.rgb(255, 185, 95) else Color.rgb(136, 146, 155))
            }
        }
    }

    fun updateHeadlightLevel(level: String) {
        val display = when (level.trim().lowercase(Locale.ROOT)) {
            "off", "desligado", "desligada" -> "DESLIGADO"
            "low", "baixo", "baixa" -> "BAIXO"
            "medium", "medio", "médio", "media", "média" -> "MÉDIO"
            "high", "alto", "alta" -> "ALTO"
            else -> level.uppercase(ptBr)
        }
        runOnUiThread { findViewById<TextView>(R.id.indicadorFarol).text = "☀ $display" }
    }

    fun updateCruiseControl(enabled: Boolean, targetSpeedKmh: Float?) {
        runOnUiThread {
            findViewById<TextView>(R.id.indicadorCruise).apply {
                val status = if (enabled) "LIGADO" else "DESLIGADO"
                val target = targetSpeedKmh?.coerceAtLeast(0f)?.toInt()?.let { "$it km/h" } ?: "-- km/h"
                text = "CRUISE: $status • $target"
                backgroundTintList = ColorStateList.valueOf(
                    if (enabled) Color.rgb(0, 165, 114) else Color.rgb(55, 65, 72)
                )
                setTextColor(if (enabled) Color.rgb(0, 33, 20) else Color.rgb(222, 227, 233))
            }
        }
    }

    fun updateEngineTemperature(celsius: Float) {
        val temperature = celsius.coerceIn(0f, 150f)
        runOnUiThread {
            val reading = "🌡 ${temperature.toInt()}°C"
            findViewById<TextView>(R.id.txtTempMotor).text = reading
            findViewById<TextView>(R.id.txtTempMotorGauge).text = reading
            findViewById<ImageView>(R.id.ponteiroTemp).rotation = dialRotation(temperature, 50f, 130f)
        }
    }

    fun updateFuelLevel(percent: Int) {
        val value = percent.coerceIn(0, 100)
        runOnUiThread {
            val reading = "⛽ $value%"
            findViewById<TextView>(R.id.txtCombustivel).text = reading
            findViewById<TextView>(R.id.txtCombustivelGauge).text = reading
            findViewById<ImageView>(R.id.ponteiroCombustivel).rotation = -90f + (value / 100f) * 180f
        }
    }

    fun updateIllumination(percent: Int) {
        runOnUiThread { findViewById<TextView>(R.id.txtIluminacao).text = "💡 ${percent.coerceIn(0, 100)}%" }
    }

    fun updateDoorState(open: Boolean) {
        runOnUiThread {
            findViewById<TextView>(R.id.indicadorPorta).apply {
                text = if (open) "PORTA: ABERTA" else "PORTA: FECHADA"
                setTextColor(if (open) Color.rgb(255, 107, 107) else Color.rgb(78, 222, 163))
            }
        }
    }

    fun updateBrakeState(pressed: Boolean) {
        runOnUiThread {
            findViewById<TextView>(R.id.indicadorFreio).apply {
                text = if (pressed) "FREIO: ON" else "FREIO: OFF"
                setTextColor(if (pressed) Color.rgb(255, 180, 171) else Color.rgb(78, 222, 163))
            }
        }
    }

    fun updateDiagnostic(message: String, fault: Boolean = false) {
        val prefix = if (fault) "Aviso: " else ""
        runOnUiThread { Toast.makeText(this, prefix + message, Toast.LENGTH_SHORT).show() }
    }

    private fun dialRotation(value: Float, minimum: Float, maximum: Float): Float {
        val fraction = ((value - minimum) / (maximum - minimum)).coerceIn(0f, 1f)
        return -135f + fraction * 270f
    }

    private fun showMessage(message: String) {
        runOnUiThread { Toast.makeText(this, message, Toast.LENGTH_SHORT).show() }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) hideSystemBars()
    }

    private fun hideSystemBars() {
        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }
}
