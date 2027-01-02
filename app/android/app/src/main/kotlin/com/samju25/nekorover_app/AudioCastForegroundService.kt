package com.samju25.nekorover_app

import android.app.Activity
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioPlaybackCaptureConfiguration
import android.media.AudioRecord
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.IBinder
import java.util.concurrent.atomic.AtomicBoolean

class AudioCastForegroundService : Service() {
    companion object {
        const val CHANNEL_ID = "neko_audio_cast"
        const val NOTIF_ID = 4201
        const val EXTRA_RESULT_CODE = "result_code"
        const val EXTRA_DATA = "result_data"

        @Volatile
        var pcmListener: ((ByteArray) -> Unit)? = null

        @Volatile
        var onStopped: (() -> Unit)? = null
    }

    private var projection: MediaProjection? = null
    private var recorder: AudioRecord? = null
    private val running = AtomicBoolean(false)
    private var workerThread: Thread? = null

    private val projectionCallback = object : MediaProjection.Callback() {
        override fun onStop() {
            stopSelf()
        }
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            stopSelf()
            return START_NOT_STICKY
        }

        createNotificationChannel()
        val notif = Notification.Builder(this, CHANNEL_ID)
            .setContentTitle("NekoRover Live Audio Cast")
            .setContentText("Streaming phone audio to NekoRover speaker")
            .setSmallIcon(android.R.drawable.ic_lock_silent_mode_off)
            .setOngoing(true)
            .build()

        // Android 10+ (API 29+) requires explicit FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION
        startForeground(NOTIF_ID, notif, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION)

        // Note: Activity.RESULT_OK is -1, Activity.RESULT_CANCELED is 0!
        val resultCode = intent?.getIntExtra(EXTRA_RESULT_CODE, Activity.RESULT_CANCELED)
            ?: Activity.RESULT_CANCELED
        @Suppress("DEPRECATION")
        val data: Intent? = intent?.getParcelableExtra(EXTRA_DATA)
        if (resultCode != Activity.RESULT_OK || data == null) {
            stopSelf()
            return START_NOT_STICKY
        }

        val mgr = getSystemService(Context.MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
        val proj = mgr.getMediaProjection(resultCode, data)
        if (proj == null) {
            stopSelf()
            return START_NOT_STICKY
        }
        projection = proj
        proj.registerCallback(projectionCallback, null)
        startCaptureLoop(proj)
        return START_NOT_STICKY
    }

    private fun startCaptureLoop(proj: MediaProjection) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return

        val captureCfg = AudioPlaybackCaptureConfiguration.Builder(proj)
            .addMatchingUsage(AudioAttributes.USAGE_MEDIA)
            .addMatchingUsage(AudioAttributes.USAGE_GAME)
            .addMatchingUsage(AudioAttributes.USAGE_UNKNOWN)
            .build()

        val format = AudioFormat.Builder()
            .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
            .setSampleRate(16000)
            .setChannelMask(AudioFormat.CHANNEL_IN_MONO)
            .build()

        val minBuf = AudioRecord.getMinBufferSize(
            16000,
            AudioFormat.CHANNEL_IN_MONO,
            AudioFormat.ENCODING_PCM_16BIT
        ).coerceAtLeast(3200)

        val rec = try {
            AudioRecord.Builder()
                .setAudioFormat(format)
                .setBufferSizeInBytes(minBuf * 2)
                .setAudioPlaybackCaptureConfig(captureCfg)
                .build()
        } catch (_: Exception) {
            stopSelf()
            return
        }

        if (rec.state != AudioRecord.STATE_INITIALIZED) {
            rec.release()
            stopSelf()
            return
        }

        recorder = rec
        try {
            rec.startRecording()
        } catch (_: Exception) {
            stopSelf()
            return
        }

        running.set(true)
        workerThread = Thread {
            val buf = ByteArray(1600) // 50 ms of 16 kHz mono 16-bit PCM
            while (running.get()) {
                val n = try {
                    rec.read(buf, 0, buf.size)
                } catch (_: Exception) {
                    -1
                }
                if (n > 0) {
                    pcmListener?.invoke(buf.copyOf(n))
                } else if (n < 0) {
                    break
                }
            }
        }.apply {
            name = "NekoAudioCast"
            start()
        }
    }

    private fun createNotificationChannel() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val ch = NotificationChannel(
                CHANNEL_ID,
                "NekoRover Audio Cast",
                NotificationManager.IMPORTANCE_LOW
            )
            val nm = getSystemService(NotificationManager::class.java)
            nm?.createNotificationChannel(ch)
        }
    }

    override fun onDestroy() {
        running.set(false)
        try {
            recorder?.stop()
        } catch (_: Exception) {}
        try {
            recorder?.release()
        } catch (_: Exception) {}
        recorder = null
        try {
            projection?.unregisterCallback(projectionCallback)
            projection?.stop()
        } catch (_: Exception) {}
        projection = null
        workerThread = null
        onStopped?.invoke()
        super.onDestroy()
    }
}
