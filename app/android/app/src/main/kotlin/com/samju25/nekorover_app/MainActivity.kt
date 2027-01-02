package com.samju25.nekorover_app

import android.Manifest
import android.app.Activity
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import androidx.core.app.ActivityCompat
import androidx.core.content.ContextCompat
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.plugin.common.EventChannel
import io.flutter.plugin.common.MethodChannel

class MainActivity : FlutterActivity() {
    companion object {
        private const val METHOD_CH = "com.samju25.nekorover/audio_cast"
        private const val EVENT_CH = "com.samju25.nekorover/audio_cast_pcm"
        private const val REQ_PROJECTION = 9142
        private const val REQ_AUDIO_PERMS = 9143
        private const val REQ_BLE_PERMS = 9144
    }

    private var pendingCastResult: MethodChannel.Result? = null
    private var pendingBleResult: MethodChannel.Result? = null
    private var eventSink: EventChannel.EventSink? = null
    private val mainHandler = Handler(Looper.getMainLooper())

    override fun configureFlutterEngine(flutterEngine: FlutterEngine) {
        super.configureFlutterEngine(flutterEngine)

        EventChannel(flutterEngine.dartExecutor.binaryMessenger, EVENT_CH)
            .setStreamHandler(object : EventChannel.StreamHandler {
                override fun onListen(arguments: Any?, events: EventChannel.EventSink?) {
                    eventSink = events
                    AudioCastForegroundService.pcmListener = { bytes ->
                        mainHandler.post { eventSink?.success(bytes) }
                    }
                    AudioCastForegroundService.onStopped = {
                        mainHandler.post { eventSink?.endOfStream() }
                    }
                }

                override fun onCancel(arguments: Any?) {
                    AudioCastForegroundService.pcmListener = null
                    AudioCastForegroundService.onStopped = null
                    eventSink = null
                }
            })

        MethodChannel(flutterEngine.dartExecutor.binaryMessenger, METHOD_CH)
            .setMethodCallHandler { call, result ->
                when (call.method) {
                    "requestBlePermissions" -> handleBlePermissions(result)
                    "startCast" -> handleStartCast(result)
                    "stopCast" -> {
                        stopService(Intent(this, AudioCastForegroundService::class.java))
                        result.success(null)
                    }
                    else -> result.notImplemented()
                }
            }
    }

    private fun handleBlePermissions(result: MethodChannel.Result) {
        if (pendingBleResult != null) {
            result.success(false)
            return
        }
        val needed = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            arrayOf(
                Manifest.permission.BLUETOOTH_SCAN,
                Manifest.permission.BLUETOOTH_CONNECT
            )
        } else {
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)
        }
        val missing = needed.filter {
            ContextCompat.checkSelfPermission(this, it) != PackageManager.PERMISSION_GRANTED
        }
        if (missing.isEmpty()) {
            result.success(true)
            return
        }
        pendingBleResult = result
        ActivityCompat.requestPermissions(this, missing.toTypedArray(), REQ_BLE_PERMS)
    }

    private fun handleStartCast(result: MethodChannel.Result) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            result.success(false)
            return
        }
        if (pendingCastResult != null) {
            result.success(false)
            return
        }
        val needed = mutableListOf(Manifest.permission.RECORD_AUDIO)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            needed.add(Manifest.permission.POST_NOTIFICATIONS)
        }
        val missing = needed.filter {
            ContextCompat.checkSelfPermission(this, it) != PackageManager.PERMISSION_GRANTED
        }
        pendingCastResult = result
        if (missing.isNotEmpty()) {
            ActivityCompat.requestPermissions(this, missing.toTypedArray(), REQ_AUDIO_PERMS)
        } else {
            launchProjectionPrompt()
        }
    }

    private fun launchProjectionPrompt() {
        val mgr = getSystemService(Context.MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
        @Suppress("DEPRECATION")
        startActivityForResult(mgr.createScreenCaptureIntent(), REQ_PROJECTION)
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        when (requestCode) {
            REQ_BLE_PERMS -> {
                val cb = pendingBleResult
                pendingBleResult = null
                val granted = grantResults.isNotEmpty() &&
                    grantResults.all { it == PackageManager.PERMISSION_GRANTED }
                cb?.success(granted)
            }
            REQ_AUDIO_PERMS -> {
                val recordIdx = permissions.indexOf(Manifest.permission.RECORD_AUDIO)
                val recordOk = recordIdx == -1 ||
                    (recordIdx < grantResults.size &&
                        grantResults[recordIdx] == PackageManager.PERMISSION_GRANTED)
                if (recordOk) {
                    launchProjectionPrompt()
                } else {
                    val cb = pendingCastResult
                    pendingCastResult = null
                    cb?.success(false)
                }
            }
        }
    }

    @Suppress("DEPRECATION")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == REQ_PROJECTION) {
            val cb = pendingCastResult
            pendingCastResult = null
            if (resultCode == Activity.RESULT_OK && data != null) {
                val svc = Intent(this, AudioCastForegroundService::class.java).apply {
                    putExtra(AudioCastForegroundService.EXTRA_RESULT_CODE, resultCode)
                    putExtra(AudioCastForegroundService.EXTRA_DATA, data)
                }
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    startForegroundService(svc)
                } else {
                    startService(svc)
                }
                cb?.success(true)
            } else {
                cb?.success(false)
            }
        }
    }
}
