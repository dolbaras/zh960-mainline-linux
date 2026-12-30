/*
 * ZH960: backend minigbm для нашего DRM-драйвера дисплея mt6582-ovl-drm.
 * Буферы — «тупые» (dumb, CMA); GPU Mali-400 (lima) импортирует их через dma-buf, а композитор
 * (drm_hwcomposer) выводит их на экран напрямую. Шаг строки выровнен под линию кэша (64 байта).
 */
#include "drv_priv.h"
#include "helpers.h"
#include "util.h"

static const uint32_t render_target_formats[] = { DRM_FORMAT_ABGR8888, DRM_FORMAT_ARGB8888,
						  DRM_FORMAT_RGB565, DRM_FORMAT_XBGR8888,
						  DRM_FORMAT_XRGB8888 };

static const uint32_t texture_source_formats[] = { DRM_FORMAT_R8, DRM_FORMAT_YVU420,
						   DRM_FORMAT_YVU420_ANDROID };

/* камера (CAMERA_WRITE/READ) и видеокодеки пишут/читают те же линейные буферы через CPU — разрешаем эти флаги для всех форматов */
static int mt6582_init(struct driver *drv)
{
	drv_add_combinations(drv, render_target_formats, ARRAY_SIZE(render_target_formats),
			     &LINEAR_METADATA, BO_USE_RENDER_MASK | BO_USE_SCANOUT | BO_USE_NON_GPU_HW);

	drv_add_combinations(drv, texture_source_formats, ARRAY_SIZE(texture_source_formats),
			     &LINEAR_METADATA, BO_USE_TEXTURE_MASK | BO_USE_NON_GPU_HW);

	return drv_modify_linear_combinations(drv);
}

static int mt6582_bo_create(struct bo *bo, uint32_t width, uint32_t height, uint32_t format,
			    uint64_t flags)
{
	/* BLOB (JPEG камеры): R8 шириной в размер буфера и высотой 1 — выравнивание высоты раздуло бы 1 МБ до 16 МБ */
	if (format == DRM_FORMAT_R8 && height == 1)
		return drv_dumb_bo_create(bo, width, height, format, flags);
	/* ширина кратна 16 пикселям: так проще и GPU, и композитору */
	width = ALIGN(width, 16);
	/* lima при импорте render target требует stride по align(width,16) и размер по align(height,16) */
	height = ALIGN(height, 16);
	return drv_dumb_bo_create(bo, width, height, format, flags);
}

static uint32_t mt6582_resolve_format(struct driver *drv, uint32_t format, uint64_t flags)
{
	switch (format) {
	case DRM_FORMAT_FLEX_IMPLEMENTATION_DEFINED:
		return DRM_FORMAT_XBGR8888;
	case DRM_FORMAT_FLEX_YCbCr_420_888:
		return DRM_FORMAT_YVU420;
	default:
		return format;
	}
}

const struct backend backend_mt6582 = {
	.name = "mediatek", /* имя DRM-драйвера дисплея (drm_driver.name) */
	.init = mt6582_init,
	.bo_create = mt6582_bo_create,
	.bo_destroy = drv_dumb_bo_destroy,
	.bo_import = drv_prime_bo_import,
	.bo_map = drv_dumb_bo_map,
	.bo_unmap = drv_bo_munmap,
	.resolve_format = mt6582_resolve_format,
};
