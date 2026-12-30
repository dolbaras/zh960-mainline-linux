/*
 * ZH960: минимальный «вендорский» Wi-Fi HAL для MT6582 CONSYS (драйвер wlan_gen2, nl80211 + wpa_supplicant).
 * Реализует только то, что нужно Wi-Fi HAL Android 9 для старта: handle, один интерфейс wlan0 и цикл событий.
 * Остальные функции остаются заглушками NOT_SUPPORTED (gscan, RTT, link layer stats и т. д.).
 */
#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include "hardware_legacy/wifi_hal.h"

struct zh960_iface {
  struct zh960_wifi* hal;
  char name[16];
};

struct zh960_wifi {
  int efd;
  bool cleanup;
  wifi_cleaned_up_handler handler;
  struct zh960_iface iface;
  wifi_interface_handle iface_ptr;
};

static wifi_error zh960_wait_for_driver_ready(void) { return WIFI_SUCCESS; }

static wifi_error zh960_initialize(wifi_handle* out) {
  zh960_wifi* h = (zh960_wifi*)calloc(1, sizeof(*h));
  if (!h) return WIFI_ERROR_OUT_OF_MEMORY;
  h->efd = eventfd(0, EFD_CLOEXEC);
  if (h->efd < 0) {
    free(h);
    return WIFI_ERROR_UNKNOWN;
  }
  h->iface.hal = h;
  strlcpy(h->iface.name, "wlan0", sizeof(h->iface.name));
  h->iface_ptr = (wifi_interface_handle)&h->iface;
  *out = (wifi_handle)h;
  return WIFI_SUCCESS;
}

static void zh960_cleanup(wifi_handle handle, wifi_cleaned_up_handler handler) {
  zh960_wifi* h = (zh960_wifi*)handle;
  h->handler = handler;
  h->cleanup = true;
  uint64_t one = 1;
  if (write(h->efd, &one, sizeof(one)) < 0) { /* цикл событий всё равно проверит флаг по таймауту */ }
}

static void zh960_event_loop(wifi_handle handle) {
  zh960_wifi* h = (zh960_wifi*)handle;
  while (!h->cleanup) {
    struct pollfd p = {h->efd, POLLIN, 0};
    poll(&p, 1, 500);
  }
  wifi_cleaned_up_handler handler = h->handler;
  close(h->efd);
  if (handler) handler(handle);
  /* структуру не освобождаем: после cleanup HAL уничтожает handle сам, а обработчик мог обратиться к нему */
}

static wifi_error zh960_get_ifaces(wifi_handle handle, int* num, wifi_interface_handle** ifaces) {
  zh960_wifi* h = (zh960_wifi*)handle;
  *num = 1;
  *ifaces = &h->iface_ptr;
  return WIFI_SUCCESS;
}

static wifi_error zh960_get_iface_name(wifi_interface_handle iface, char* name, size_t size) {
  zh960_iface* i = (zh960_iface*)iface;
  strlcpy(name, i->name, size);
  return WIFI_SUCCESS;
}

static wifi_error zh960_get_supported_feature_set(wifi_interface_handle, feature_set* set) {
  *set = 0;
  return WIFI_SUCCESS;
}

wifi_error init_wifi_vendor_hal_func_table(wifi_hal_fn* fn) {
  if (!fn) return WIFI_ERROR_UNKNOWN;
  fn->wifi_initialize = zh960_initialize;
  fn->wifi_wait_for_driver_ready = zh960_wait_for_driver_ready;
  fn->wifi_cleanup = zh960_cleanup;
  fn->wifi_event_loop = zh960_event_loop;
  fn->wifi_get_ifaces = zh960_get_ifaces;
  fn->wifi_get_iface_name = zh960_get_iface_name;
  fn->wifi_get_supported_feature_set = zh960_get_supported_feature_set;
  return WIFI_SUCCESS;
}
