#include "usb_rec.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "acid_rec.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "panel_uart.h"
#include "usb/msc_host.h"
#include "usb/msc_host_vfs.h"

#define REC_MOUNT "/usb"
#define REC_SR 48000U
#define REC_BPS (REC_SR * 4U)               // 192 000 байт/с (стерео int16)
#define REC_RING_BYTES (512U * 1024U)       // ~2.7 с запаса в PSRAM (степень двойки)
#define REC_CHUNK_BYTES (16U * 1024U)       // кусок записи на флешку (~85 мс, кратно секторам и кластерам)
#define REC_MAX_BYTES 0x7FFF0000U           // ~2 ГБ: безопасный предел 32-битного WAV
#define REC_MIN_FREE_MB 2U

static const char *TAG = "usb_rec";

enum {
    EV_MSC_CONN = 1,
    EV_MSC_DISC = 2,
    EV_CMD = 3,
};

typedef struct {
    uint8_t kind;
    uint8_t u8;
    msc_host_device_handle_t handle;
} rec_ev_t;

static QueueHandle_t s_ev_q;
static acid_rec_ring_t s_ring;
static uint8_t *s_ring_mem;
static int s_active; // атомарно: 1 - synth_task пишет в кольцо

// Состояние для панели (пишет только задача usb_rec, читает panel_uart под спинлоком).
static portMUX_TYPE s_st_mux = portMUX_INITIALIZER_UNLOCKED;
static pl_rec_state_t s_st;

// Рабочие поля задачи usb_rec (трогаются только из неё).
static msc_host_device_handle_t s_dev;
static msc_host_vfs_handle_t s_vfs;
static FILE *s_file;
static uint32_t s_data_bytes;
static uint16_t s_file_num;
static uint16_t s_free_mb;
static uint8_t s_cur_state = PL_REC_NO_USB;
static uint8_t s_cur_err = PL_REC_ERR_NONE;
static uint16_t s_cur_sec;

static void publish_state(void)
{
    pl_rec_state_t next = {
        .state = s_cur_state,
        .err = s_cur_err,
        .sec = s_cur_sec,
        .free_mb = s_free_mb,
        .file_num = s_file_num,
    };
    portENTER_CRITICAL(&s_st_mux);
    s_st = next;
    portEXIT_CRITICAL(&s_st_mux);
    panel_uart_rec_due();
}

void usb_rec_get_state(pl_rec_state_t *out)
{
    portENTER_CRITICAL(&s_st_mux);
    *out = s_st;
    portEXIT_CRITICAL(&s_st_mux);
}

void usb_rec_feed(const int16_t *pcm, size_t frames)
{
    if (__atomic_load_n(&s_active, __ATOMIC_ACQUIRE)) {
        acid_rec_ring_push(&s_ring, pcm, frames);
    }
}

void usb_rec_cmd(uint8_t cmd)
{
    if (!s_ev_q) {
        return;
    }
    rec_ev_t ev = {.kind = EV_CMD, .u8 = cmd};
    xQueueSend(s_ev_q, &ev, 0);
}

static void msc_event_cb(const msc_host_event_t *event, void *arg)
{
    (void)arg;
    if (!s_ev_q) {
        return;
    }
    rec_ev_t ev = {0};
    if (event->event == MSC_DEVICE_CONNECTED) {
        ev.kind = EV_MSC_CONN;
        ev.u8 = event->device.address;
        xQueueSend(s_ev_q, &ev, pdMS_TO_TICKS(50));
    } else if (event->event == MSC_DEVICE_DISCONNECTED) {
        ev.kind = EV_MSC_DISC;
        ev.handle = event->device.handle;
        xQueueSend(s_ev_q, &ev, pdMS_TO_TICKS(50));
    }
}

static uint16_t query_free_mb(void)
{
    uint64_t total = 0, free_b = 0;
    if (esp_vfs_fat_info(REC_MOUNT, &total, &free_b) != ESP_OK) {
        return 0;
    }
    uint64_t mb = free_b / (1024ULL * 1024ULL);
    return mb > 65535ULL ? 65535U : (uint16_t)mb;
}

static int find_next_file_num(int start_from)
{
    char name[16], path[32];
    struct stat st;
    if (start_from < 1 || start_from > 999) {
        start_from = 1;
    }
    for (int n = start_from; n <= 999; n++) {
        if (!acid_rec_filename(name, sizeof name, n)) {
            continue;
        }
        snprintf(path, sizeof path, REC_MOUNT "/%s", name);
        if (stat(path, &st) != 0) {
            return n;
        }
    }
    return 0;
}

static int drain_ring(size_t min_bytes)
{
    while (s_file && acid_rec_ring_used(&s_ring) >= min_bytes && acid_rec_ring_used(&s_ring) > 0) {
        const uint8_t *ptr = NULL;
        size_t n = acid_rec_ring_peek(&s_ring, &ptr, REC_CHUNK_BYTES);
        if (n == 0) {
            break;
        }
        size_t wr = fwrite(ptr, 1, n, s_file);
        acid_rec_ring_consume(&s_ring, n);
        if (wr != n) {
            ESP_LOGE(TAG, "write failed (%u/%u, errno %d)", (unsigned)wr, (unsigned)n, errno);
            return 0;
        }
        s_data_bytes += (uint32_t)wr;
        if (s_data_bytes >= REC_MAX_BYTES) {
            return -1; // достигнут предел WAV
        }
    }
    return 1;
}

static void stop_recording(int io_ok, uint8_t err_code)
{
    __atomic_store_n(&s_active, 0, __ATOMIC_RELEASE);
    if (!s_file) {
        return;
    }
    if (io_ok) {
        s_cur_state = PL_REC_SAVING;
        publish_state();
        if (drain_ring(1) == 0) {
            io_ok = 0;
            err_code = PL_REC_ERR_IO;
        }
    }
    if (io_ok) {
        uint8_t hdr[ACID_REC_WAV_HDR_SIZE];
        acid_rec_wav_header(hdr, REC_SR, s_data_bytes);
        if (fseek(s_file, 0, SEEK_SET) != 0 || fwrite(hdr, 1, sizeof hdr, s_file) != sizeof hdr ||
            fflush(s_file) != 0 || fsync(fileno(s_file)) != 0) {
            ESP_LOGE(TAG, "header finalize failed (errno %d)", errno);
            io_ok = 0;
            err_code = PL_REC_ERR_IO;
        }
    }
    fclose(s_file);
    s_file = NULL;

    uint32_t drops = __atomic_load_n(&s_ring.drops, __ATOMIC_RELAXED);
    ESP_LOGI(TAG, "rec stopped: file #%u, %u bytes (%u s), drops %u, ok %d", (unsigned)s_file_num,
             (unsigned)s_data_bytes, (unsigned)(s_data_bytes / REC_BPS), (unsigned)drops, io_ok);

    if (s_vfs) {
        s_free_mb = query_free_mb();
        s_cur_sec = 0;
        if (io_ok) {
            s_cur_state = PL_REC_READY;
            s_cur_err = drops ? PL_REC_ERR_DROP : PL_REC_ERR_NONE;
        } else {
            s_cur_state = PL_REC_ERR;
            s_cur_err = err_code;
        }
        publish_state();
    }
}

static void start_recording(void)
{
    if (!s_vfs || !s_ring_mem || s_file) {
        return;
    }
    s_free_mb = query_free_mb();
    if (s_free_mb < REC_MIN_FREE_MB) {
        ESP_LOGW(TAG, "not enough free space: %u MB", (unsigned)s_free_mb);
        s_cur_state = PL_REC_ERR;
        s_cur_err = PL_REC_ERR_FULL;
        publish_state();
        return;
    }
    int num = find_next_file_num(s_file_num ? s_file_num + 1 : 1);
    if (num == 0) {
        num = find_next_file_num(1);
    }
    if (num == 0) {
        s_cur_state = PL_REC_ERR;
        s_cur_err = PL_REC_ERR_FULL;
        publish_state();
        return;
    }
    char name[16], path[32];
    acid_rec_filename(name, sizeof name, num);
    snprintf(path, sizeof path, REC_MOUNT "/%s", name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        ESP_LOGE(TAG, "fopen %s failed (errno %d)", path, errno);
        s_cur_state = PL_REC_ERR;
        s_cur_err = PL_REC_ERR_IO;
        publish_state();
        return;
    }
    uint8_t hdr[ACID_REC_WAV_HDR_SIZE];
    acid_rec_wav_header(hdr, REC_SR, 0);
    if (fwrite(hdr, 1, sizeof hdr, f) != sizeof hdr) {
        fclose(f);
        s_cur_state = PL_REC_ERR;
        s_cur_err = PL_REC_ERR_IO;
        publish_state();
        return;
    }
    acid_rec_ring_reset(&s_ring);
    s_file = f;
    s_file_num = (uint16_t)num;
    s_data_bytes = 0;
    s_cur_sec = 0;
    s_cur_err = PL_REC_ERR_NONE;
    s_cur_state = PL_REC_ACTIVE;
    __atomic_store_n(&s_active, 1, __ATOMIC_RELEASE);
    ESP_LOGI(TAG, "rec started: %s (free %u MB)", path, (unsigned)s_free_mb);
    publish_state();
}

static void unmount_device(void)
{
    __atomic_store_n(&s_active, 0, __ATOMIC_RELEASE);
    if (s_file) {
        fclose(s_file);
        s_file = NULL;
    }
    if (s_vfs) {
        msc_host_vfs_unregister(s_vfs);
        s_vfs = NULL;
    }
    if (s_dev) {
        msc_host_uninstall_device(s_dev);
        s_dev = NULL;
    }
    s_free_mb = 0;
    s_cur_sec = 0;
    s_file_num = 0;
    s_cur_err = PL_REC_ERR_NONE;
    s_cur_state = PL_REC_NO_USB;
    publish_state();
}

static void mount_device(uint8_t addr)
{
    if (s_dev) {
        unmount_device();
    }
    esp_err_t err = msc_host_install_device(addr, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "msc install_device addr %u failed: %s", addr, esp_err_to_name(err));
        s_dev = NULL;
        return;
    }
    const esp_vfs_fat_mount_config_t mcfg = {
        .format_if_mount_failed = false,
        .max_files = 2,
        .allocation_unit_size = 0,
    };
    err = msc_host_vfs_register(s_dev, REC_MOUNT, &mcfg, &s_vfs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "msc vfs_register failed: %s", esp_err_to_name(err));
        msc_host_uninstall_device(s_dev);
        s_dev = NULL;
        s_vfs = NULL;
        s_cur_state = PL_REC_ERR;
        s_cur_err = PL_REC_ERR_IO;
        publish_state();
        return;
    }
    s_free_mb = query_free_mb();
    s_file_num = 0;
    s_cur_sec = 0;
    s_cur_err = PL_REC_ERR_NONE;
    s_cur_state = PL_REC_READY;
    ESP_LOGI(TAG, "usb flash mounted at %s, free %u MB", REC_MOUNT, (unsigned)s_free_mb);
    publish_state();
}

static void rec_task(void *arg)
{
    (void)arg;
    for (;;) {
        rec_ev_t ev;
        TickType_t wait = s_file ? pdMS_TO_TICKS(20) : portMAX_DELAY;
        if (xQueueReceive(s_ev_q, &ev, wait) == pdTRUE) {
            if (ev.kind == EV_MSC_CONN) {
                mount_device(ev.u8);
            } else if (ev.kind == EV_MSC_DISC) {
                ESP_LOGI(TAG, "usb flash disconnected");
                unmount_device();
            } else if (ev.kind == EV_CMD) {
                if (ev.u8 == PL_REC_CMD_START || (ev.u8 == PL_REC_CMD_TOGGLE && !s_file)) {
                    start_recording();
                } else if (ev.u8 == PL_REC_CMD_STOP || (ev.u8 == PL_REC_CMD_TOGGLE && s_file)) {
                    stop_recording(1, PL_REC_ERR_NONE);
                }
            }
        }
        if (s_file) {
            int r = drain_ring(REC_CHUNK_BYTES);
            if (r == 0) {
                stop_recording(0, PL_REC_ERR_IO);
            } else if (r < 0) {
                stop_recording(1, PL_REC_ERR_NONE);
            } else {
                uint16_t sec = (uint16_t)(s_data_bytes / REC_BPS);
                uint8_t drop_err = __atomic_load_n(&s_ring.drops, __ATOMIC_RELAXED) ? PL_REC_ERR_DROP : PL_REC_ERR_NONE;
                if (sec != s_cur_sec || drop_err != s_cur_err) {
                    s_cur_sec = sec;
                    s_cur_err = drop_err;
                    publish_state();
                }
            }
        }
    }
}

esp_err_t usb_rec_start(void)
{
    s_ring_mem = heap_caps_malloc(REC_RING_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_ring_mem || !acid_rec_ring_init(&s_ring, s_ring_mem, REC_RING_BYTES)) {
        ESP_LOGE(TAG, "ring alloc failed (%u bytes PSRAM)", (unsigned)REC_RING_BYTES);
        return ESP_ERR_NO_MEM;
    }
    s_ev_q = xQueueCreate(8, sizeof(rec_ev_t));
    if (!s_ev_q) {
        return ESP_ERR_NO_MEM;
    }
    const msc_host_driver_config_t cfg = {
        .create_backround_task = true,
        .task_priority = 3,
        .stack_size = 4096,
        .core_id = 0,
        .callback = msc_event_cb,
        .callback_arg = NULL,
    };
    esp_err_t err = msc_host_install(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "msc_host_install failed: %s", esp_err_to_name(err));
        return err;
    }
    // Приоритет 2 на ядре 0: ниже slot1 (6), usb_lib (5), midi (4), msc_bg (3), выше stats (1).
    xTaskCreatePinnedToCore(rec_task, "usb_rec", 4096, NULL, 2, NULL, 0);
    ESP_LOGI(TAG, "usb recorder ready (%u KB PSRAM ring)", (unsigned)(REC_RING_BYTES / 1024));
    return ESP_OK;
}
