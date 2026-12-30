// SPDX-License-Identifier: GPL-2.0
/*
 * Разметка общей памяти ccmni без самих сетевых интерфейсов.
 *
 * Модем проверяет очереди приёма сразу после получения параметров (иначе ASSERT
 * error_check.c:219). Значения те же, что в ccmni_v2_reset_buffers() из ccmni_v2_net.c
 * (GPL, MediaTek): 256 ячеек приёма, из них 100 с буферами, передача пустая.
 */
#include <ccci_common.h>
#include <ccci_platform.h>
#include <ccmni_net.h>

void zh_ccmni_smem_init(int md_id)
{
	smem_alloc_t *s = get_md_smem_layout(md_id);
	int port, i;

	if (!s || !s->ccci_ccmni_smem_dl_base_virt)
		return;

	for (port = 0; port < CCMNI_V2_PORT_NUM; port++) {
		shared_mem_ccmni_t *m = (shared_mem_ccmni_t *)s->ccci_ccmni_ctl_smem_base_virt[port];

		if (!m)
			continue;
		memset(m, 0, sizeof(*m));
		for (i = 0; i < CCMNI_CTRL_Q_RX_SIZE_DEFAULT; i++) {
			unsigned int off = (CCMNI_CTRL_Q_RX_SIZE_DEFAULT * port + i) * CCMNI_SINGLE_BUFF_SIZE +
					   CCMNI_BUFF_HEADER_SIZE + CCMNI_BUFF_DBG_INFO_SIZE;
			unsigned char *virt = (unsigned char *)s->ccci_ccmni_smem_dl_base_virt + off;

			m->q_rx_ringbuff[i].ptr = (unsigned char *)(unsigned long)
				(s->ccci_ccmni_smem_dl_base_phy + off - md_2_ap_phy_addr_offset_fixed);
			*(unsigned int *)(virt - CCMNI_BUFF_HEADER_SIZE) = CCMNI_BUFF_HEADER;
			*(unsigned int *)(virt + CCMNI_BUFF_DATA_FIELD_SIZE) = CCMNI_BUFF_FOOTER;
		}
		m->rx_control.avai_in = CCMNI_CTRL_Q_RX_SIZE_DEFAULT - 1;
		m->rx_control.q_length = CCMNI_CTRL_Q_RX_SIZE;
	}
	wmb();
	CCCI_MSG_INF(md_id, "ctl", "очереди ccmni размечены\n");
}
