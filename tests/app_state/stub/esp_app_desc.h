/**
 * @file esp_app_desc.h
 * @brief Stub of the ESP-IDF application descriptor for the supervisor host
 *        tests (TASK-506A)
 *
 * `main/app_main.c` logs the running image description and, in the
 * ThingsBoard profile only, hands it to the OTA supervisor.  The Home
 * Assistant profile uses it for the boot banner alone, but the type must
 * exist for the file to compile.
 */
#ifndef KLC_TEST_STUB_ESP_APP_DESC_H
#define KLC_TEST_STUB_ESP_APP_DESC_H

typedef struct esp_app_desc {
    unsigned magic_word;
    unsigned secure_version;
    unsigned reserved1[2];
    char version[32];
    char project_name[32];
    char time[16];
    char date[16];
    char idf_ver[32];
} esp_app_desc_t;

const esp_app_desc_t *esp_app_get_description(void);

#endif /* KLC_TEST_STUB_ESP_APP_DESC_H */
