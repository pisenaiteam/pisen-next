package com.pisen.next

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.ImageFormat
import android.graphics.Matrix
import android.graphics.RectF
import android.graphics.SurfaceTexture
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.hardware.camera2.params.OutputConfiguration
import android.hardware.camera2.params.SessionConfiguration
import android.media.Image
import android.media.ImageReader
import android.os.Handler
import android.os.HandlerThread
import android.util.Size
import android.view.Surface
import android.view.TextureView
import android.view.View
import com.google.zxing.BarcodeFormat
import com.google.zxing.BinaryBitmap
import com.google.zxing.DecodeHintType
import com.google.zxing.MultiFormatReader
import com.google.zxing.PlanarYUVLuminanceSource
import com.google.zxing.ReaderException
import com.google.zxing.common.GlobalHistogramBinarizer
import com.google.zxing.common.HybridBinarizer
import io.flutter.plugin.common.StandardMessageCodec
import io.flutter.plugin.platform.PlatformView
import io.flutter.plugin.platform.PlatformViewFactory
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.max

/**
 * 扫码的取景框（lib/host/scanner.dart）。只认二维码，认出来就把内容报给 Dart；画面不存，也不出这个进程。
 * 不问权限：没授权就报 denied，由页面先问好再放它。
 *
 * 认码用 ZXing：安卓系统自己不带；谷歌的 ML Kit 不是开源许可，国内手机也多半没有它要的谷歌服务。
 * 相机直接用系统接口：官方的 CameraX 会带进来五十来个库，这里只要一路预览、一路灰度图。
 */
class PnScan(context: Context) : TextureView(context), PlatformView, TextureView.SurfaceTextureListener {
    private val cameras = context.getSystemService(CameraManager::class.java)
    private val main = context.mainExecutor
    private var size = Size(1280, 720)
    private var device: CameraDevice? = null
    private var frames: ImageReader? = null

    /** 每次开、关都加一。开相机要等，回话时可能已经不要它了。 */
    private var turn = 0
    private var on = false

    /** 从相机接画面的线程，和认码的线程分开：认一张要几十毫秒，占着画面不还，预览会一顿一顿。 */
    private val hand = HandlerThread("pisen.scan").apply { start() }
    private val handler = Handler(hand.looper)
    private val worker = Executors.newSingleThreadExecutor()
    private val busy = AtomicBoolean()
    private var gray = ByteArray(0)
    private val reader = MultiFormatReader().apply {
        setHints(
            mapOf(
                DecodeHintType.POSSIBLE_FORMATS to listOf(BarcodeFormat.QR_CODE),
                DecodeHintType.TRY_HARDER to true,
                DecodeHintType.ALSO_INVERTED to true,
            ),
        )
    }

    init {
        surfaceTextureListener = this
    }

    // 画面准备好、并且看得见才开；切到后台、从页面上拿掉就关，不占着相机。
    override fun onSurfaceTextureAvailable(s: SurfaceTexture, w: Int, h: Int) = open()
    override fun onSurfaceTextureSizeChanged(s: SurfaceTexture, w: Int, h: Int) = fit()
    override fun onSurfaceTextureUpdated(s: SurfaceTexture) {}
    override fun onSurfaceTextureDestroyed(s: SurfaceTexture): Boolean {
        close()
        return true
    }

    override fun onWindowVisibilityChanged(visibility: Int) {
        super.onWindowVisibilityChanged(visibility)
        if (visibility == VISIBLE) open() else close()
    }

    override fun getView(): View = this

    override fun dispose() {
        close()
        // 在接画面的线程上收尾：它手里可能正好有一张要交给认码线程。
        handler.post { worker.shutdown() }
        hand.quitSafely()
    }

    private fun close() {
        on = false
        turn++
        device?.close()
        device = null
        frames?.let { handler.post { it.close() } }
        frames = null
    }

    private fun fail(why: String) {
        close()
        PnNative.emit("scan", mapOf("why" to why))
    }

    @SuppressLint("MissingPermission")
    private fun open() {
        if (on || !isAvailable || windowVisibility != VISIBLE) return
        if (PnPerms.status("camera") != "granted") return fail("denied")
        on = true
        val me = ++turn
        try {
            val id = cameras.cameraIdList.firstOrNull {
                cameras.getCameraCharacteristics(it).get(CameraCharacteristics.LENS_FACING) ==
                    CameraCharacteristics.LENS_FACING_BACK
            } ?: return fail("no_camera")
            val map = cameras.getCameraCharacteristics(id).get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)!!
            // 两路一样大。再大也认得差不多，只是更慢。
            val both = map.getOutputSizes(ImageFormat.YUV_420_888).toSet()
            size = map.getOutputSizes(SurfaceTexture::class.java)
                .filter { it in both && it.width <= 1280 && it.height <= 960 }
                .maxBy { it.width * it.height }
            fit()
            cameras.openCamera(id, main, object : CameraDevice.StateCallback() {
                override fun onOpened(c: CameraDevice) {
                    if (me != turn) return c.close()
                    device = c
                    runCatching { watch(c) }.onFailure { fail("no_camera") }
                }

                // 被别的 App 拿走了。等回到这一页再开。
                override fun onDisconnected(c: CameraDevice) {
                    if (me == turn) close() else c.close()
                }

                override fun onError(c: CameraDevice, error: Int) {
                    if (me == turn) fail("no_camera")
                    c.close()
                }
            })
        } catch (_: Exception) {
            // 公司策略禁用、被占着、没有合适的尺寸……对用户都是一回事：相机用不了。
            fail("no_camera")
        }
    }

    private fun watch(c: CameraDevice) {
        val me = turn
        val shown = Surface(surfaceTexture!!.apply { setDefaultBufferSize(size.width, size.height) })
        val r = ImageReader.newInstance(size.width, size.height, ImageFormat.YUV_420_888, 3)
        frames = r
        r.setOnImageAvailableListener({ it.acquireLatestImage()?.use(::take) }, handler)
        val ask = c.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW).apply {
            addTarget(shown)
            addTarget(r.surface)
            set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_PICTURE)
        }
        val ready = object : CameraCaptureSession.StateCallback() {
            override fun onConfigured(s: CameraCaptureSession) {
                if (me == turn) runCatching { s.setRepeatingRequest(ask.build(), null, null) }.onFailure { fail("no_camera") }
            }

            override fun onConfigureFailed(s: CameraCaptureSession) {
                if (me == turn) fail("no_camera")
            }
        }
        val outs = listOf(OutputConfiguration(shown), OutputConfiguration(r.surface))
        c.createCaptureSession(SessionConfiguration(SessionConfiguration.SESSION_REGULAR, outs, main, ready))
    }

    /**
     * 系统默认把画面拉伸到铺满。改成按原比例铺满、多出来的裁掉，横着拿时再转正。
     * 算法同官方示例 Camera2Basic 的 configureTransform。
     */
    private fun fit() {
        if (width == 0 || height == 0) return
        val all = RectF(0f, 0f, width.toFloat(), height.toFloat())
        // 相机的画面是横的，系统已经按竖着拿手机转正过，所以宽高对调。
        val pic = RectF(0f, 0f, size.height.toFloat(), size.width.toFloat())
        pic.offset(all.centerX() - pic.centerX(), all.centerY() - pic.centerY())
        val quarter = display?.rotation ?: 0
        val (w, h) = if (quarter % 2 == 0) all.width() to all.height() else all.height() to all.width()
        val scale = max(w / pic.width(), h / pic.height())
        setTransform(
            Matrix().apply {
                setRectToRect(all, pic, Matrix.ScaleToFit.FILL)
                postScale(scale, scale, all.centerX(), all.centerY())
                postRotate(-90f * quarter, all.centerX(), all.centerY())
            },
        )
    }

    /** 抄一份亮度就把画面还给相机。上一张还没认完，这一张就不要了。 */
    private fun take(frame: Image) {
        if (!busy.compareAndSet(false, true)) return
        val y = frame.planes[0]
        val n = y.buffer.remaining()
        if (gray.size != n) gray = ByteArray(n)
        y.buffer.get(gray)
        val stride = y.rowStride
        val w = frame.width
        val h = frame.height
        worker.execute {
            val text = read(gray, stride, w, h)
            busy.set(false)
            if (text != null) main.execute { if (on) PnNative.emit("scan", mapOf("text" to text)) }
        }
    }

    private fun read(y: ByteArray, stride: Int, w: Int, h: Int): String? {
        // 每行末尾可能有补位，所以整宽传行距，再裁成真宽。
        val src = PlanarYUVLuminanceSource(y, stride, h, 0, 0, w, h, false)
        // 暗处噪点多，分块定阈值会把大块纯色认花，认不出来就再用整张定一次。
        return listOf(HybridBinarizer(src), GlobalHistogramBinarizer(src)).firstNotNullOfOrNull {
            try {
                reader.decodeWithState(BinaryBitmap(it)).text
            } catch (_: ReaderException) {
                null
            }
        }
    }

    object Factory : PlatformViewFactory(StandardMessageCodec.INSTANCE) {
        const val TYPE = "pisen_next/scan"
        override fun create(context: Context, viewId: Int, args: Any?): PlatformView = PnScan(context)
    }
}
