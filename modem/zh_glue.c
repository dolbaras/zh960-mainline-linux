// SPDX-License-Identifier: GPL-2.0
/*
 * ZH960: замена платформенных частей ядра 3.4 для драйвера модема CCCI на 7.4.
 * Адреса регистров и прерывания MT6582, память модема (стоковый резерв LK 0xbc000000, 24 МиБ, в DT он no-map),
 * включение питания домена MD1 (как spm_mtcmos_ctrl_mdsys1), функции mtk_ccci_helper.
 */
#include <linux/moduleparam.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/irqdomain.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <mach/zh_hw.h>
#include <mach/mtk_ccci_helper.h>

#define MD_MEM_PHY		0xbc000000u
#define MD_MEM_SIZE		(22 * SZ_1M)
#define MD_SMEM_PHY		(MD_MEM_PHY + MD_MEM_SIZE)
#define MD_SMEM_SIZE		(2 * SZ_1M)

#define SPM_POWERON_CONFIG_SET	0x000
#define SPM_PROJECT_CODE	0xb16
#define SPM_MD_PWR_CON		0x284
#define SPM_PWR_STATUS		0x60c
#define SPM_PWR_STATUS_S	0x610
#define PWR_RST_B		BIT(0)
#define PWR_ISO			BIT(1)
#define PWR_ON			BIT(2)
#define PWR_ON_S		BIT(3)
#define PWR_CLK_DIS		BIT(4)
#define MD_SRAM_PDN		BIT(8)
#define MD1_PWR_STA		BIT(0)
#define TOPAXI_PROT_EN		0x220
#define TOPAXI_PROT_STA1	0x228
#define MD1_PROT_MASK		0x00b8

void __iomem *zh_infracfg, *zh_mcucfg, *zh_ccif_ap, *zh_ccif_md, *zh_debugtop, *zh_toprgu;
unsigned int zh_ccif_irq, zh_mdwdt_irq;
static void __iomem *zh_spm;

int ccci_mach_init(void);

static void spm_md_set(u32 set, u32 clr)
{
	writel((readl(zh_spm + SPM_MD_PWR_CON) | set) & ~clr, zh_spm + SPM_MD_PWR_CON);
}

int md_power_on(int id)
{
	u32 v;
	int ret;

	writel((SPM_PROJECT_CODE << 16) | 1, zh_spm + SPM_POWERON_CONFIG_SET);
	spm_md_set(PWR_ON, 0);
	spm_md_set(PWR_ON_S, 0);
	ret = readl_poll_timeout(zh_spm + SPM_PWR_STATUS, v, v & MD1_PWR_STA, 10, 100000);
	if (!ret)
		ret = readl_poll_timeout(zh_spm + SPM_PWR_STATUS_S, v, v & MD1_PWR_STA, 10, 100000);
	if (ret) {
		pr_err("zh960_ccci: домен MD1 не включился\n");
		return ret;
	}
	spm_md_set(0, PWR_CLK_DIS);
	spm_md_set(0, PWR_ISO);
	spm_md_set(PWR_RST_B, 0);
	spm_md_set(0, MD_SRAM_PDN);
	writel(readl(zh_infracfg + TOPAXI_PROT_EN) & ~MD1_PROT_MASK, zh_infracfg + TOPAXI_PROT_EN);
	ret = readl_poll_timeout(zh_infracfg + TOPAXI_PROT_STA1, v, !(v & MD1_PROT_MASK), 10, 100000);
	pr_info("zh960_ccci: MD1 включён (PWR_CON=%08x)\n", readl(zh_spm + SPM_MD_PWR_CON));
	return ret;
}

int md_power_off(int id, unsigned int timeout)
{
	u32 v;

	writel((SPM_PROJECT_CODE << 16) | 1, zh_spm + SPM_POWERON_CONFIG_SET);
	writel(readl(zh_infracfg + TOPAXI_PROT_EN) | MD1_PROT_MASK, zh_infracfg + TOPAXI_PROT_EN);
	if (readl_poll_timeout(zh_infracfg + TOPAXI_PROT_STA1, v, (v & MD1_PROT_MASK) == MD1_PROT_MASK, 10, 100000))
		pr_warn("zh960_ccci: защита шины MD1 не подтверждена (%08x)\n", v);
	spm_md_set(MD_SRAM_PDN, 0);
	spm_md_set(PWR_ISO, 0);
	spm_md_set(PWR_CLK_DIS, PWR_RST_B);
	spm_md_set(0, PWR_ON | PWR_ON_S);
	readl_poll_timeout(zh_spm + SPM_PWR_STATUS, v, !(v & MD1_PWR_STA), 10, 100000);
	pr_info("zh960_ccci: MD1 выключен\n");
	return 0;
}

/* ---------- mtk_ccci_helper ---------- */

unsigned int get_md_mem_start_addr(int md_id)		{ return MD_MEM_PHY; }
unsigned int get_md_share_mem_start_addr(int md_id)	{ return MD_SMEM_PHY; }
unsigned int get_smem_base_addr(int md_id)		{ return MD_MEM_PHY; }
unsigned int get_resv_mem_size_for_md(int md_id)	{ return MD_MEM_SIZE; }
unsigned int get_resv_share_mem_size_for_md(int md_id)	{ return MD_SMEM_SIZE; }
unsigned int get_modem_is_enabled(int md_id)		{ return md_id == 0; }
/*
 * Прошивка модема: 2G (modem_1_2g_n.img) или 3G (modem_1_wg_n.img). По умолчанию 2G: 3G-прошивка
 * на этом чипе останавливается на проверке eFuse «FDD-прошивка на TDD-чипе».
 */
static int md_3g;
module_param(md_3g, int, 0444);
MODULE_PARM_DESC(md_3g, "1: 3G-прошивка wg_n, 0: 2G");

unsigned int get_modem_support(int md_id)		{ return md_3g ? modem_wg : modem_2g; }
unsigned int set_modem_support(int md_id, int md_type)	{ return 0; }
unsigned int get_nr_modem(void)				{ return 1; }
AP_IMG_TYPE get_ap_img_ver(void)			{ return md_3g ? AP_IMG_3G : AP_IMG_2G; }

void get_md_post_fix(int md_id, char buf[], char buf_ex[])
{
	if (buf)
		snprintf(buf, 12, "%d_%s_n", md_id + 1, md_3g ? "wg" : "2g");
	if (buf_ex)
		snprintf(buf_ex, 12, "%d_%s_n_E1", md_id + 1, md_3g ? "wg" : "2g");
}

int get_td_eint_info(int md_id, char *name, unsigned int len)		{ return -1; }
int get_md_gpio_info(int md_id, char *name, unsigned int len)		{ return -1; }
int get_md_gpio_val(int md_id, unsigned int num)			{ return -1; }
int get_md_adc_info(int md_id, char *name, unsigned int len)		{ return -1; }
int get_md_adc_val(int md_id, unsigned int num)			{ return -1; }
int get_dram_type_clk(int *clk, int *type)				{ return -1; }
int get_eint_attr(char *name, unsigned int name_len, unsigned int type, char *result, unsigned int *len) { return -1; }
int get_bat_info(unsigned int para)					{ return -1; }

static ccci_kern_cb_func_t zh_kern[MAX_KERN_API];
static int (*zh_sys_notify)(int, unsigned int, unsigned int);
static ccci_sys_cb_func_t zh_sys_cb[256];

int register_ccci_kern_func(unsigned int id, ccci_kern_cb_func_t func)
{
	if (id >= MAX_KERN_API)
		return -EINVAL;
	zh_kern[id] = func;
	return 0;
}

int register_ccci_kern_func_by_md_id(int md_id, unsigned int id, ccci_kern_cb_func_t func)
{
	return register_ccci_kern_func(id, func);
}

int exec_ccci_kern_func(unsigned int id, char *buf, unsigned int len)
{
	return id < MAX_KERN_API && zh_kern[id] ? zh_kern[id](0, buf, len) : -ENOENT;
}

int exec_ccci_kern_func_by_md_id(int md_id, unsigned int id, char *buf, unsigned int len)
{
	return exec_ccci_kern_func(id, buf, len);
}

void register_suspend_notify(int md_id, unsigned int id, void (*func)(int))	{ }
void register_resume_notify(int md_id, unsigned int id, void (*func)(int))	{ }

int register_sys_msg_notify_func(int md_id, int (*func)(int, unsigned int, unsigned int))
{
	zh_sys_notify = func;
	return 0;
}

int notify_md_by_sys_msg(int md_id, unsigned int msg, unsigned int data)
{
	return zh_sys_notify ? zh_sys_notify(md_id, msg, data) : -ENOENT;
}

int register_ccci_sys_call_back(int md_id, unsigned int id, ccci_sys_cb_func_t func)
{
	if (id >= 256)
		return -EINVAL;
	zh_sys_cb[id] = func;
	return 0;
}

void exec_ccci_sys_call_back(int md_id, int cb_id, int data)
{
	if (cb_id >= 0 && cb_id < 256 && zh_sys_cb[cb_id])
		zh_sys_cb[cb_id](md_id, data);
}

int register_filter_func(char cmd[], ccci_filter_cb_func_t store, ccci_filter_cb_func_t show)	{ return 0; }

/* ---------- загрузка ---------- */

static unsigned int zh_map_irq(int spi, unsigned int type)
{
	struct of_phandle_args a = { .args_count = 3, .args = { 0, spi, type } };
	unsigned int irq;

	a.np = of_find_compatible_node(NULL, NULL, "mediatek,mt6577-sysirq");
	if (!a.np)
		return 0;
	irq = irq_create_of_mapping(&a);
	of_node_put(a.np);
	return irq;
}

int zh_ccci_hw_init(void)
{
	zh_infracfg = ioremap(0x10001000, 0x1000);
	zh_mcucfg = ioremap(0x10200000, 0x1000);
	zh_ccif_ap = ioremap(0x1020a000, 0x1000);
	zh_ccif_md = ioremap(0x1020b000, 0x1000);
	zh_debugtop = ioremap(0x10100000, 0x20000);
	zh_toprgu = ioremap(0x10007000, 0x1000);
	zh_spm = ioremap(0x10006000, 0x1000);
	zh_ccif_irq = zh_map_irq(100, IRQ_TYPE_LEVEL_LOW);
	zh_mdwdt_irq = zh_map_irq(163, IRQ_TYPE_EDGE_FALLING);
	if (!zh_infracfg || !zh_mcucfg || !zh_ccif_ap || !zh_ccif_md || !zh_debugtop || !zh_toprgu || !zh_spm ||
	    !zh_ccif_irq || !zh_mdwdt_irq)
		return -ENOMEM;
	pr_info("zh960_ccci: irq ccif=%u md_wdt=%u, память MD %08x (+%08x)\n", zh_ccif_irq, zh_mdwdt_irq,
		MD_MEM_PHY, MD_MEM_SIZE + MD_SMEM_SIZE);
	return ccci_mach_init();
}

/* сетевой интерфейс мобильных данных (ccmni) пока не перенесён */
void ccmni_v2_dump(int md_id)			{ }
void ccmni_ipo_h_restore(int md_id)		{ }
int ccmni_init(int md_id)			{ return 0; }
void ccmni_exit(int md_id)			{ }
void md_fast_dormancy(int md_id)		{ }
unsigned int get_sim_switch_type(void)		{ return 0; }
void ccci_helper_exit(void)			{ }
unsigned int get_max_DRAM_size(void)		{ return 0x40000000; }	/* 1 ГиБ */
unsigned int get_phys_offset(void)		{ return 0x80000000; }
