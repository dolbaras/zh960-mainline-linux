// SPDX-License-Identifier: GPL-2.0
/*
 * Минимальный KMS-драйвер вывода MT6582 (ZH960): сканирует буфер слоем 2 блока DISP OVL (физ. 0x14007000).
 * Конвейер OVL -> COLOR -> BLS -> RDMA -> DSI и сама панель уже запущены загрузчиком (LK) и не трогаются:
 * драйвер лишь переключает адрес слоя 2 (RGB565, как у LK) на CMA-буфер, обеспечивая нормальный KMS
 * (dumb-буферы в CMA, переключение кадров, DPMS через подсветку, vblank по таймеру) для wlroots/phoc/Mesa.
 * Режим фиксирован: 800x1280 RGB565, ~62 Гц (параметры LK: fps=6174).
 *
 * DT: compatible = "jlinksz,mt6582-ovl-drm"; reg = <0x14007000 0x1000>; backlight = <&backlight> (необязательно).
 */
#include <linux/backlight.h>
#include <linux/debugfs.h>
#include <linux/dma-mapping.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#include <drm/clients/drm_client_setup.h>
#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_connector.h>
#include <drm/drm_crtc.h>
#include <drm/drm_drv.h>
#include <drm/drm_fb_dma_helper.h>
#include <drm/drm_fbdev_dma.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem_atomic_helper.h>
#include <drm/drm_gem_dma_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_modes.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_simple_kms_helper.h>
#include <drm/drm_vblank.h>

#define OVL_SRC_CON	0x2c
#define OVL_L2_CON	0x70
#define OVL_L2_SRC_SIZE	0x78
#define OVL_L2_OFFSET	0x7c
#define OVL_L2_ADDR	0x80
#define OVL_L2_PITCH	0x84
/* MM_MUTEX 0: регистры OVL теневые, применяются при отпускании мьютекса (как в downstream disp_path_get/release_mutex) */
#define MUTEX0_EN	0x20
#define MUTEX0		0x24
#define MUTEX_LOCKED	BIT(1)
#define L2_EN		BIT(2)
#define L3_EN		BIT(3)
#define L_CON_RGB565	(1 << 12)	/* поле CLRFMT [15:12] = 1 (RGB565), источник — память, без альфы */
#define L_RGB_SWAP	BIT(25)	/* поменять местами R и B (XBGR8888/ABGR8888 от Mesa/minigbm) */
#define L_CON_XRGB8888	((4 << 12) | 0xff)	/* CLRFMT = 4 (xRGB8888: байты B,G,R,x как DRM_FORMAT_XRGB8888), альфа отключена */

#define PANEL_W		800
#define PANEL_H		1280
#define PANEL_HZ	62

struct mt6582_ovl {
	struct drm_device drm;
	struct drm_simple_display_pipe pipe;
	struct drm_connector conn;
	void __iomem *ovl;
	void __iomem *mutex;
	struct backlight_device *bl;
	struct hrtimer vblank_timer;
	ktime_t period;
};

#define to_ovl(d) container_of(d, struct mt6582_ovl, drm)

/* --- vblank по таймеру (аппаратного прерывания кадра пока нет) --- */
static enum hrtimer_restart ovl_vblank_cb(struct hrtimer *t)
{
	struct mt6582_ovl *o = container_of(t, struct mt6582_ovl, vblank_timer);

	hrtimer_forward_now(t, o->period);
	drm_crtc_handle_vblank(&o->pipe.crtc);
	return HRTIMER_RESTART;
}

static int ovl_enable_vblank(struct drm_simple_display_pipe *pipe)
{
	struct mt6582_ovl *o = to_ovl(pipe->crtc.dev);

	hrtimer_start(&o->vblank_timer, o->period, HRTIMER_MODE_REL);
	return 0;
}

static void ovl_disable_vblank(struct drm_simple_display_pipe *pipe)
{
	struct mt6582_ovl *o = to_ovl(pipe->crtc.dev);

	hrtimer_cancel(&o->vblank_timer);
}

/* debugfs: что сейчас сканирует плоскость (сырой дамп буфера = содержимое экрана) — только в отладочной сборке */
#if IS_ENABLED(CONFIG_DRM_MT6582_OVL_DEBUG)
static ssize_t ovl_scanout_read(struct file *f, char __user *buf, size_t n, loff_t *pos)
{
	struct mt6582_ovl *o = file_inode(f)->i_private;
	struct drm_framebuffer *fb = o->pipe.plane.state ? o->pipe.plane.state->fb : NULL;
	struct drm_gem_dma_object *g;

	if (!fb)
		return 0;
	g = drm_fb_dma_get_gem_obj(fb, 0);
	if (!g || !g->vaddr)
		return -ENODEV;
	return simple_read_from_buffer(buf, n, pos, g->vaddr, fb->pitches[0] * fb->height);
}

static const struct file_operations ovl_scanout_fops = {
	.owner = THIS_MODULE, .open = simple_open, .read = ovl_scanout_read, .llseek = default_llseek,
};
#endif

/* --- слой 2 OVL --- */
static void ovl_lock(struct mt6582_ovl *o)
{
	u32 v;

	writel(1, o->mutex + MUTEX0_EN);
	writel(1, o->mutex + MUTEX0);
	if (readl_poll_timeout(o->mutex + MUTEX0, v, v & MUTEX_LOCKED, 1, 10000))
		dev_warn(o->drm.dev, "MM_MUTEX0: не захвачен\n");
}

static void ovl_unlock(struct mt6582_ovl *o)
{
	writel(0, o->mutex + MUTEX0);	/* регистры применятся на следующем кадре */
}

static void ovl_set_layer(struct mt6582_ovl *o, struct drm_plane_state *ps)
{
	struct drm_framebuffer *fb = ps->fb;
	dma_addr_t addr = drm_fb_dma_get_gem_addr(fb, ps, 0);

	u32 con;

	switch (fb->format->format) {
	case DRM_FORMAT_XRGB8888:
	case DRM_FORMAT_ARGB8888:
		con = L_CON_XRGB8888;
		break;
	case DRM_FORMAT_XBGR8888:
	case DRM_FORMAT_ABGR8888:
		con = L_CON_XRGB8888 | L_RGB_SWAP;
		break;
	default:
		con = L_CON_RGB565;
	}
	writel(con, o->ovl + OVL_L2_CON);
	writel((fb->height << 16) | fb->width, o->ovl + OVL_L2_SRC_SIZE);
	writel(0, o->ovl + OVL_L2_OFFSET);
	writel(fb->pitches[0], o->ovl + OVL_L2_PITCH);
	writel(lower_32_bits(addr), o->ovl + OVL_L2_ADDR);
}

static void ovl_pipe_enable(struct drm_simple_display_pipe *pipe, struct drm_crtc_state *cs,
			    struct drm_plane_state *ps)
{
	struct mt6582_ovl *o = to_ovl(pipe->crtc.dev);
	u32 src;

	ovl_lock(o);
	ovl_set_layer(o, ps);
	src = readl(o->ovl + OVL_SRC_CON);
	writel((src | L2_EN) & ~L3_EN, o->ovl + OVL_SRC_CON);	/* L3 держал второй буфер LK */
	ovl_unlock(o);
	if (o->bl)
		backlight_enable(o->bl);
	drm_crtc_vblank_on(&pipe->crtc);
}

static void ovl_pipe_disable(struct drm_simple_display_pipe *pipe)
{
	struct mt6582_ovl *o = to_ovl(pipe->crtc.dev);

	drm_crtc_vblank_off(&pipe->crtc);
	if (o->bl)
		backlight_disable(o->bl);
}

static void ovl_pipe_update(struct drm_simple_display_pipe *pipe, struct drm_plane_state *old)
{
	struct mt6582_ovl *o = to_ovl(pipe->crtc.dev);
	struct drm_crtc *crtc = &pipe->crtc;
	struct drm_pending_vblank_event *ev = crtc->state->event;

	if (pipe->plane.state->fb) {
		ovl_lock(o);
		ovl_set_layer(o, pipe->plane.state);
		ovl_unlock(o);
	}

	if (ev) {
		crtc->state->event = NULL;
		spin_lock_irq(&crtc->dev->event_lock);
		if (drm_crtc_vblank_get(crtc) == 0)
			drm_crtc_arm_vblank_event(crtc, ev);
		else
			drm_crtc_send_vblank_event(crtc, ev);
		spin_unlock_irq(&crtc->dev->event_lock);
	}
}

static int ovl_prepare_fb(struct drm_simple_display_pipe *pipe, struct drm_plane_state *ps)
{
	return drm_gem_plane_helper_prepare_fb(&pipe->plane, ps);
}

static const struct drm_simple_display_pipe_funcs ovl_pipe_funcs = {
	.enable = ovl_pipe_enable,
	.disable = ovl_pipe_disable,
	.update = ovl_pipe_update,
	.prepare_fb = ovl_prepare_fb,
	.enable_vblank = ovl_enable_vblank,
	.disable_vblank = ovl_disable_vblank,
};

static const u32 ovl_formats[] = { DRM_FORMAT_XRGB8888, DRM_FORMAT_ARGB8888, DRM_FORMAT_XBGR8888,
				   DRM_FORMAT_ABGR8888, DRM_FORMAT_RGB565 };

/* --- виртуальный разъём --- */
static int ovl_conn_get_modes(struct drm_connector *c)
{
	struct drm_display_mode *m = drm_cvt_mode(c->dev, PANEL_W, PANEL_H, PANEL_HZ, false, false, false);

	if (!m)
		return 0;
	m->type |= DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(c, m);
	return 1;
}

static const struct drm_connector_helper_funcs ovl_conn_helper = { .get_modes = ovl_conn_get_modes };

static const struct drm_connector_funcs ovl_conn_funcs = {
	.reset = drm_atomic_helper_connector_reset,
	.fill_modes = drm_helper_probe_single_connector_modes,
	.destroy = drm_connector_cleanup,
	.atomic_duplicate_state = drm_atomic_helper_connector_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_connector_destroy_state,
};

static const struct drm_mode_config_funcs ovl_mode_funcs = {
	.fb_create = drm_gem_fb_create,
	.atomic_check = drm_atomic_helper_check,
	.atomic_commit = drm_atomic_helper_commit,
};

DEFINE_DRM_GEM_DMA_FOPS(ovl_fops);

static const struct drm_driver ovl_driver = {
	.driver_features = DRIVER_MODESET | DRIVER_GEM | DRIVER_ATOMIC,
	.name = "mediatek",	/* имя для Mesa kmsro (mediatek_dri.so) */
	.desc = "MT6582 OVL scanout (ZH960)",
	.major = 1,
	.minor = 0,
	.fops = &ovl_fops,
	DRM_GEM_DMA_DRIVER_OPS,
	DRM_FBDEV_DMA_DRIVER_OPS,
};

static int ovl_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mt6582_ovl *o;
	struct drm_device *drm;
	int ret;

	o = devm_drm_dev_alloc(dev, &ovl_driver, struct mt6582_ovl, drm);
	if (IS_ERR(o))
		return PTR_ERR(o);
	drm = &o->drm;
	platform_set_drvdata(pdev, o);

	o->ovl = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(o->ovl))
		return PTR_ERR(o->ovl);
	o->mutex = devm_platform_ioremap_resource(pdev, 1);
	if (IS_ERR(o->mutex))
		return PTR_ERR(o->mutex);
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	o->bl = devm_of_find_backlight(dev);
	if (IS_ERR(o->bl))
		return PTR_ERR(o->bl);

	ret = drmm_mode_config_init(drm);
	if (ret)
		return ret;
	drm->mode_config.min_width = PANEL_W;
	drm->mode_config.max_width = PANEL_W;
	drm->mode_config.min_height = PANEL_H;
	drm->mode_config.max_height = PANEL_H;
	drm->mode_config.preferred_depth = 16;
	drm->mode_config.funcs = &ovl_mode_funcs;

	ret = drm_connector_init(drm, &o->conn, &ovl_conn_funcs, DRM_MODE_CONNECTOR_DSI);
	if (ret)
		return ret;
	drm_connector_helper_add(&o->conn, &ovl_conn_helper);
	o->conn.status = connector_status_connected;
	o->conn.display_info.width_mm = 135;	/* около 10,1" */
	o->conn.display_info.height_mm = 216;

	ret = drm_simple_display_pipe_init(drm, &o->pipe, &ovl_pipe_funcs, ovl_formats, ARRAY_SIZE(ovl_formats),
					   NULL, &o->conn);
	if (ret)
		return ret;
	drm_plane_enable_fb_damage_clips(&o->pipe.plane);

	hrtimer_setup(&o->vblank_timer, ovl_vblank_cb, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	o->period = ns_to_ktime(NSEC_PER_SEC * 100ULL / 6174);	/* fps=6174 из командной строки LK: 61,74 Гц */
	ret = drm_vblank_init(drm, 1);
	if (ret)
		return ret;

	drm_mode_config_reset(drm);

	ret = drm_dev_register(drm, 0);
	if (ret)
		return ret;
#if IS_ENABLED(CONFIG_DRM_MT6582_OVL_DEBUG)
	debugfs_create_file("scanout", 0444, drm->debugfs_root, o, &ovl_scanout_fops);
#endif
	drm_client_setup_with_fourcc(drm, DRM_FORMAT_RGB565);
	dev_info(dev, "OVL L2 scanout: SRC_CON=0x%x L2_ADDR=0x%x (от загрузчика)\n",
		 readl(o->ovl + OVL_SRC_CON), readl(o->ovl + OVL_L2_ADDR));
	return 0;
}

static void ovl_remove(struct platform_device *pdev)
{
	struct mt6582_ovl *o = platform_get_drvdata(pdev);

	drm_dev_unregister(&o->drm);
	drm_atomic_helper_shutdown(&o->drm);
}

static const struct of_device_id ovl_of_match[] = { { .compatible = "jlinksz,mt6582-ovl-drm" }, {} };
MODULE_DEVICE_TABLE(of, ovl_of_match);

static struct platform_driver ovl_pdrv = {
	.probe = ovl_probe,
	.remove = ovl_remove,
	.driver = { .name = "mt6582-ovl-drm", .of_match_table = ovl_of_match },
};
module_platform_driver(ovl_pdrv);

MODULE_DESCRIPTION("MT6582 OVL scanout KMS driver (ZH960)");
MODULE_LICENSE("GPL");
