#!/usr/bin/env python3
"""Патчи внешнего камерного HAL Android 9 (hardware/interfaces/camera/device/3.4/default) под V4L2-драйвер ZH960.
Вызывается из a9_link.sh: a9_patch_camera.py <дерево>. Идемпотентен (метка ZH960_CAM).
1) принимать V4L2_PIX_FMT_YUYV (драйвер отдаёт YUYV/RGB24/SBGGR10, MJPEG нет) и конвертировать libyuv::YUY2ToI420;
2) лицо камеры по номеру /dev/videoN: 0 — тыловая, 1 — фронтальная (иначе EXTERNAL — приложения камер такие не показывают)."""
import sys

t = sys.argv[1] + "/hardware/interfaces/camera/device/3.4/default/"
dev = t + "ExternalCameraDevice.cpp"
ses = t + "ExternalCameraDeviceSession.cpp"


def edit(path, pairs, marker="ZH960_CAM"):
    s = open(path).read()
    if marker in s:
        return
    for a, b in pairs:
        if a not in s:
            sys.exit("нет фрагмента в %s: %s" % (path, a[:60]))
        s = s.replace(a, b, 1)
    open(path, "w").write(s)


edit(dev, [
    ("const std::array<uint32_t, /*size*/1> kSupportedFourCCs {{\n    V4L2_PIX_FMT_MJPEG\n}};",
     "const std::array<uint32_t, /*size*/2> kSupportedFourCCs {{ /* ZH960_CAM */\n    V4L2_PIX_FMT_YUYV,\n    V4L2_PIX_FMT_MJPEG\n}};"),
    ("const uint8_t facing = ANDROID_LENS_FACING_EXTERNAL;",
     "const uint8_t facing = (!mCameraId.empty() && mCameraId.back() == '1') ? ANDROID_LENS_FACING_FRONT : ANDROID_LENS_FACING_BACK; /* ZH960_CAM */"),
])
edit(ses, [
    ("    if (req->frameIn->mFourcc != V4L2_PIX_FMT_MJPEG) {",
     "    if (req->frameIn->mFourcc != V4L2_PIX_FMT_MJPEG && req->frameIn->mFourcc != V4L2_PIX_FMT_YUYV) { /* ZH960_CAM */"),
    ("    int res = libyuv::MJPGToI420(\n            inData, inDataSize,",
     "    int res = (req->frameIn->mFourcc == V4L2_PIX_FMT_YUYV) ? libyuv::YUY2ToI420(\n            inData, req->frameIn->mWidth * 2,\n"
     "            static_cast<uint8_t*>(mYu12FrameLayout.y), mYu12FrameLayout.yStride,\n"
     "            static_cast<uint8_t*>(mYu12FrameLayout.cb), mYu12FrameLayout.cStride,\n"
     "            static_cast<uint8_t*>(mYu12FrameLayout.cr), mYu12FrameLayout.cStride,\n"
     "            mYu12Frame->mWidth, mYu12Frame->mHeight) : libyuv::MJPGToI420(\n            inData, inDataSize,"),
])
# ориентация сенсоров из свойств persist.zh960.cam.orient.{back,front} (по умолчанию 90/90 — фронтальная у ZH960 стоит вверх ногами относительно «телефонной» 270; поправить без пересборки: setprop + перезапуск провайдера)
edit(dev, [
    ('#include "android-base/macros.h"', '#include "android-base/macros.h"\n#include <cutils/properties.h> /* ZH960_ORIENT */'),
    ("    const int32_t orientation = 0;",
     "    const bool zhFront = !mCameraId.empty() && mCameraId.back() == '1';\n"
     "    const int32_t orientation = property_get_int32(zhFront ? \"persist.zh960.cam.orient.front\" : \"persist.zh960.cam.orient.back\", zhFront ? 90 : 90);"),
], marker="ZH960_ORIENT")

# идентификаторы камер "0"/"1" вместо "/dev/video0" (Camera2 кладёт id в имя файла настроек — слэш роняет приложение)
prov = sys.argv[1] + "/hardware/interfaces/camera/provider/2.4/default/ExternalCameraProvider.cpp"
ps = open(prov).read()
if "ZH960_CAM" not in ps:
    old = 'std::string deviceName = std::string("device@3.4/external/") + devName;'
    new = 'std::string deviceName = std::string("device@3.4/external/") + (strncmp(devName, "/dev/video", 10) ? devName : devName + 10); /* ZH960_CAM */'
    assert ps.count(old) == 2
    ps = ps.replace(old, new)
    a = "    if (mCameraStatusMap.count(cameraDeviceName) == 0 ||"
    assert a in ps
    ps = ps.replace(a, '    if (!cameraId.empty() && cameraId[0] != \'/\') cameraId = "/dev/video" + cameraId; /* ZH960_CAM */\n' + a, 1)
    open(prov, "w").write(ps)

# CameraService (API1) отфильтровывает размеры предпросмотра с частотой < 29,97 к/с — наши камеры дают до 5: порог 1 к/с
edit(sys.argv[1] + "/frameworks/av/services/camera/libcameraservice/api1/client2/Parameters.h", [
    ("MIN_PREVIEW_RECORD_FPS = 29.97;", "MIN_PREVIEW_RECORD_FPS = 1.0; /* ZH960_CAM */"),
])
print("камерный HAL: патч применён")
