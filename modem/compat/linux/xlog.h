#include <linux/printk.h>
#define ANDROID_LOG_INFO 4
#define ANDROID_LOG_DEBUG 3
#define ANDROID_LOG_ERROR 6
#define xlog_printk(prio, tag, fmt, ...) printk(KERN_INFO fmt, ##__VA_ARGS__)
