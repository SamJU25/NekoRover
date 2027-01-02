package com.samju25.nekorover_app

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.plugin.common.EventChannel
import io.flutter.plugin.common.MethodChannel

class MainActivity : FlutterActivity() {
    companion object {
        private const val METHOD_CH = "com.samju25.nekorover/audio_cast"
        private const val EVENT_CH = "com.samju25.nekorover/audio_cast_pcm"
        private const val REQ_PROJECTION = 9142
    }

    private var pendingResult: MethodChannel.Result? = null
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
                }

                override fun onCancel(arguments: Any?) {
                    AudioCastForegroundService.pcmListener = null
                    eventSink = null
                }
            })

        MethodChannel(flutterEngine.dartExecutor.binaryMessenger, METHOD_CH)
            .setMethodCallHandler { call, result ->
                when (call.method) {
                    "startCast" -> {
                        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
                            result.success(false)
                            return@setMethodCallHandler
                        }
                        val mgr = getSystemService(Context.MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
                        pendingResult = result
                        @Suppress("DEPRECATION")
                        startActivityForResult(mgr.createScreenCaptureIntent(), REQ_PROJECTION)
                    }
                    "stopCast" -> {
                        stopService(Intent(this, AudioCastForegroundService::class.java))
                        result.success(null)
                    }
                    else -> result.notImplemented()
                }
            }
    }

    @Suppress("DEPRECATION")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == REQ_PROJECTION) {
            val cb = pendingResult
            pendingResult = null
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
