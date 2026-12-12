/**
 * @file esp_ota_ops.h
 * @brief Stub of the ESP-IDF OTA partition API for the supervisor host tests
 *        (TASK-506A)
 *
 * `app_main()` reads the running partition's label for its boot banner.  The
 * bootloader handshake itself goes through the OSAL (`osal_ota.h`), which the
 * test double controls, so this header only has to describe a partition.
 */
#ifndef KLC_TEST_STUB_ESP_OTA_OPS_H
#define KLC_TEST_STUB_ESP_OTA_OPS_H

typedef struct esp_partition_t {
    unsigned type;
    unsigned subtype;
    unsigned address;
    unsigned size;
    char label[17];
    unsigned encrypted;
} esp_partition_t;

const esp_partition_t *esp_ota_get_running_partition(void);

#endif /* KLC_TEST_STUB_ESP_OTA_OPS_H */
