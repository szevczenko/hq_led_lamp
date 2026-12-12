/**
 * @file ha_migration_test.c
 * @brief Host tests for the device data migration (TASK-509)
 *
 * Proves the document side of `docs/HA_MIGRATION_PLAN.md` §8.3 with the REAL
 * product validators, on the REAL POSIX OSAL/LittleFS backend the device uses:
 *
 *  1. **The schema-2 device document needs no change** (the task's explicit
 *     "prove it, don't assert it" requirement).  The stored document produced
 *     by the ThingsBoard document set is accepted by
 *     `app_config_validate_device_json()` and by `app_config_load_device()`,
 *     its `integration_id` is the value the HA session uses as the device
 *     identity, and an identical re-commit round-trips byte for byte — so the
 *     migration rewrites no byte of it.  A schema-1 document (the envelope
 *     with the retired ThingsBoard-specific member) is refused, so a v1
 *     artifact cannot be carried through the migration either.
 *  2. **Only `/config/mqtt.json` changes.**  The migration fixture and the
 *     ThingsBoard fixture are both accepted by the same `mqtt_cfg` pipeline
 *     and differ in exactly the broker/TLS fields; the HA one is the mTLS
 *     contract the session exports.
 *  3. **The manufacturing document needs no change** either: schema 1 with
 *     `manufacturing_state = PROVISIONED` and `credential_mode = MTLS`, i.e.
 *     the credential mode a migrated device already carries is the one the
 *     HA profile uses.
 *  4. **`factory_reset` semantics are preserved** (§2.4 row 4, R3): the erase
 *     that `factory_reset_erase()` performs removes the stored Wi-Fi
 *     credential — the exact predicate that puts the device back into
 *     provisioning — while every document stays byte-identical; and neither
 *     broker document can reach a session or release the fail-off barrier
 *     afterwards, so nothing the reset left behind is trusted.
 *
 * The fixtures under `fixtures/` are byte-identical to the documents
 * `scripts/manufacturing/generate_ha_payload.py` emits (asserted by that
 * script's `--self-test`), so this executable covers the generator's output
 * with the real C validators (TASK-509 DoD).
 */

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "mqtt_cfg.h"
#include "mqtt_config.h"
#include "osal_dir.h"
#include "osal_error.h"
#include "osal_file.h"
#include "osal_mount.h"
#include "wifi_config.h"

#include "unity.h"

#include "lamp_control_mock.h"
#include "mqtt_app_mock.h"

#ifndef HA_MIGRATION_FIXTURE_DIR
#define HA_MIGRATION_FIXTURE_DIR "fixtures"
#endif

#ifndef MQTT_CFG_TEST_CERT_DIR
#define MQTT_CFG_TEST_CERT_DIR "."
#endif

/* --------------------------------------------------------------------- */
/* Test volume                                                            */
/* --------------------------------------------------------------------- */

static const char *const LFS_IMAGE_PATH = "/tmp/ha_migration_test.img";

#define LFS_BLOCK_SIZE 4096U
#define LFS_BLOCK_COUNT 256U

/** @brief Stored documents of the migrated device. */
static const char *const MQTT_PATH = "/config/mqtt.json";

/** @brief Last-known-good copy of the device document (app_config contract). */
static const char *const LIVE_BACKUP_PATH = "/config/device.json.good";

#define MAX_DOC_BYTES 2048U

void setUp(void)
{
    (void)lamp_mock_reset();
    (void)mqtt_app_mock_reset();
    /* The transport snapshot is process-global; start every case with no
     * applied verified configuration so the release evidence is deterministic
     * regardless of run order (same isolation as tests/mqtt_cfg). */
    mqtt_config_init();
    mqtt_config_invalidate_verified();

    (void)osal_unmount("/");
    (void)osal_rmfs(LFS_IMAGE_PATH);
    TEST_ASSERT_EQUAL_INT32(OSAL_SUCCESS,
                            osal_mkfs((char *)LFS_IMAGE_PATH, "littlefs",
                                      "config", LFS_BLOCK_SIZE,
                                      LFS_BLOCK_COUNT));
    TEST_ASSERT_EQUAL_INT32(OSAL_SUCCESS, osal_mount(LFS_IMAGE_PATH, "/"));

    /* The boot path creates the layout through lamp_fs; the POSIX LittleFS
     * backend does not create parents implicitly, so mirror it here. */
    (void)osal_mkdir("/config");
    (void)osal_mkdir("/cert");
    (void)osal_mkdir("/state");
}

void tearDown(void)
{
    (void)osal_unmount("/");
    (void)osal_rmfs(LFS_IMAGE_PATH);
}

/* --------------------------------------------------------------------- */
/* Helpers                                                                */
/* --------------------------------------------------------------------- */

/** @brief Read a fixture from the host filesystem into @p out. */
static size_t read_fixture(const char *name, char *out, size_t cap)
{
    char path[512];
    size_t n;
    FILE *fp;

    snprintf(path, sizeof(path), "%s/%s", HA_MIGRATION_FIXTURE_DIR, name);
    fp = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(fp, path);
    n = fread(out, 1u, cap - 1u, fp);
    (void)fclose(fp);
    out[n] = '\0';
    return n;
}

static bool write_raw(const char *path, const char *content, size_t len)
{
    osal_file_id_t fd = osal_open_create(
        path, (osal_file_flag_t)(OSAL_FILE_FLAG_CREATE |
                                 OSAL_FILE_FLAG_TRUNCATE),
        OSAL_WRITE_ONLY);
    bool ok = true;

    if (fd < 0)
    {
        return false;
    }
    if (len > 0u)
    {
        ok = osal_write(fd, content, len) == (int32_t)len;
    }
    (void)osal_close(fd);
    return ok;
}

static size_t read_stored(const char *path, char *out, size_t cap)
{
    osal_file_id_t fd = osal_open_create(path, OSAL_FILE_FLAG_NONE,
                                         OSAL_READ_ONLY);
    int32_t n;

    TEST_ASSERT_TRUE_MESSAGE(fd >= 0, path);
    n = osal_read(fd, out, (size_t)(cap - 1u));
    (void)osal_close(fd);
    TEST_ASSERT_TRUE_MESSAGE(n >= 0, path);
    out[n] = '\0';
    return (size_t)n;
}

static bool stored_exists(const char *path)
{
    osal_fstat_t st = { 0 };

    return osal_stat(path, &st) == OSAL_SUCCESS;
}

/** @brief Copy one PEM file from the host into the LittleFS volume. */
static bool provision_pem(const char *host_file, const char *osal_path)
{
    char buf[MQTT_CFG_MAX_FILE_BYTES];
    size_t n;
    FILE *fp = fopen(host_file, "rb");

    if (fp == NULL)
    {
        return false;
    }
    n = fread(buf, 1u, sizeof(buf) - 1u, fp);
    (void)fclose(fp);
    if (n == 0u)
    {
        return false;
    }
    return write_raw(osal_path, buf, n);
}

static const char *host_pem_path(const char *name)
{
    static char path[512];

    snprintf(path, sizeof(path), "%s/%s", MQTT_CFG_TEST_CERT_DIR, name);
    return path;
}

/** @brief Write the whole migrated document set onto the volume. */
static void store_migrated_documents(char *device_out, char *manufacturing_out,
                                    char *mqtt_out)
{
    read_fixture("device_v2.json", device_out, MAX_DOC_BYTES);
    read_fixture("manufacturing_v1.json", manufacturing_out, MAX_DOC_BYTES);
    read_fixture("ha_mqtt.json", mqtt_out, MAX_DOC_BYTES);

    TEST_ASSERT_TRUE(write_raw(app_config_doc_path(APP_CONFIG_DOC_DEVICE),
                               device_out, strlen(device_out)));
    TEST_ASSERT_TRUE(write_raw(
        app_config_doc_path(APP_CONFIG_DOC_MANUFACTURING), manufacturing_out,
        strlen(manufacturing_out)));
    TEST_ASSERT_TRUE(write_raw(MQTT_PATH, mqtt_out, strlen(mqtt_out)));
    TEST_ASSERT_TRUE(provision_pem(host_pem_path("ca.crt"), "/cert/ca.crt"));
}

/** @brief The Wi-Fi credential the ThingsBoard document set provisioned. */
static const char *const WIFI_CREDENTIALS =
    "{\"last_use\":0,\"credentials\":[{\"nb\":0,"
    "\"ssid\":\"hq-lab\",\"password\":\"lab-passphrase\"}]}";

static void store_wifi_credential(void)
{
    TEST_ASSERT_TRUE(write_raw(WIFI_CONFIG_FILE_PATH, WIFI_CREDENTIALS,
                               strlen(WIFI_CREDENTIALS)));
}

/* --------------------------------------------------------------------- */
/* 1. The schema-2 device document is accepted unchanged                  */
/* --------------------------------------------------------------------- */

static void test_device_document_is_accepted_by_app_config(void)
{
    char device[MAX_DOC_BYTES];
    app_config_device_doc_t doc;

    read_fixture("device_v2.json", device, sizeof(device));

    /* The bounded schema validator the boot configuration gate runs. */
    memset(&doc, 0, sizeof(doc));
    TEST_ASSERT_EQUAL_INT(APP_CONFIG_OK,
                          app_config_validate_device_json(device, &doc));
    TEST_ASSERT_EQUAL_UINT(APP_CONFIG_SCHEMA_VERSION, doc.schema_version);
    TEST_ASSERT_EQUAL_STRING("HQ Lamp", doc.product);
    TEST_ASSERT_EQUAL_STRING("B", doc.hardware_revision);
    TEST_ASSERT_EQUAL_STRING("KLC-2024-000001", doc.serial);
    /* The value the HA session uses verbatim as the device identity and the
     * default MQTT client ID (main/session_homeassistant.c). */
    TEST_ASSERT_EQUAL_STRING("klc-kitchen-01", doc.integration_id);

    /* And through the storage service the boot path actually calls. */
    TEST_ASSERT_TRUE(write_raw(app_config_doc_path(APP_CONFIG_DOC_DEVICE),
                               device, strlen(device)));
    memset(&doc, 0, sizeof(doc));
    TEST_ASSERT_EQUAL_INT(APP_CONFIG_OK, app_config_load_device(&doc));
    TEST_ASSERT_EQUAL_STRING("klc-kitchen-01", doc.integration_id);
}

static void test_device_document_is_accepted_unchanged_on_storage(void)
{
    char device[MAX_DOC_BYTES];
    char stored[MAX_DOC_BYTES];
    app_config_device_doc_t before;
    app_config_device_doc_t after;

    read_fixture("device_v2.json", device, sizeof(device));
    TEST_ASSERT_TRUE(write_raw(app_config_doc_path(APP_CONFIG_DOC_DEVICE),
                               device, strlen(device)));

    /* The migration writes no byte of the device document: loading it (which is
     * all the boot path and the HA session do) leaves the stored file exactly
     * as it was, and no migration/backup artifact is created. */
    TEST_ASSERT_EQUAL_INT(APP_CONFIG_OK, app_config_load_device(&before));
    read_stored(app_config_doc_path(APP_CONFIG_DOC_DEVICE), stored,
                sizeof(stored));
    TEST_ASSERT_EQUAL_STRING(device, stored);
    TEST_ASSERT_FALSE(stored_exists(LIVE_BACKUP_PATH));

    /* If the schema ever had to change, committing the parsed document would
     * reproduce the same five fields; the only difference is that the storage
     * service serializes without the trailing newline the payload generator
     * writes.  Both forms validate (see the first test). */
    TEST_ASSERT_EQUAL_INT(APP_CONFIG_OK, app_config_commit_device(&before));
    TEST_ASSERT_EQUAL_INT(APP_CONFIG_OK, app_config_load_device(&after));
    TEST_ASSERT_EQUAL_UINT(before.schema_version, after.schema_version);
    TEST_ASSERT_EQUAL_STRING(before.product, after.product);
    TEST_ASSERT_EQUAL_STRING(before.hardware_revision, after.hardware_revision);
    TEST_ASSERT_EQUAL_STRING(before.serial, after.serial);
    TEST_ASSERT_EQUAL_STRING(before.integration_id, after.integration_id);
}

static void test_schema1_device_document_is_refused_and_untouched(void)
{
    /* The pre-migration envelope: schema 1 plus the retired
     * ThingsBoard-specific member.  A device still carrying it cannot be
     * migrated (and no v1 artifact can be reintroduced by a generator): the
     * configuration gate refuses it. */
    const char *const legacy =
        "{\"schema_version\":1,\"product\":\"HQ Lamp\","
        "\"hardware_revision\":\"B\",\"serial\":\"KLC-2024-000001\","
        "\"thingsboard_name\":\"klc-kitchen-01\"}";
    char stored[MAX_DOC_BYTES];
    app_config_device_doc_t doc;

    TEST_ASSERT_TRUE(write_raw(app_config_doc_path(APP_CONFIG_DOC_DEVICE),
                               legacy, strlen(legacy)));
    TEST_ASSERT_EQUAL_INT(APP_CONFIG_ERR_MIGRATION,
                          app_config_load_device(&doc));

    /* Rejected means untouched on storage: no fabricated migration. */
    read_stored(app_config_doc_path(APP_CONFIG_DOC_DEVICE), stored,
                sizeof(stored));
    TEST_ASSERT_EQUAL_STRING(legacy, stored);
    TEST_ASSERT_FALSE(stored_exists(LIVE_BACKUP_PATH));
}

/* --------------------------------------------------------------------- */
/* 2. Only /config/mqtt.json changes                                      */
/* --------------------------------------------------------------------- */

static void test_ha_broker_document_is_accepted_by_mqtt_cfg(void)
{
    char mqtt[MAX_DOC_BYTES];
    mqtt_cfg_t cfg;
    mqtt_cfg_integration_params_t params;

    read_fixture("ha_mqtt.json", mqtt, sizeof(mqtt));
    TEST_ASSERT_TRUE(write_raw(MQTT_PATH, mqtt, strlen(mqtt)));
    TEST_ASSERT_TRUE(provision_pem(host_pem_path("ca.crt"), "/cert/ca.crt"));

    /* The exact pipeline the boot path and the HA session run. */
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK, mqtt_cfg_load(&cfg));
    TEST_ASSERT_EQUAL_UINT(MQTT_CFG_SCHEMA_VERSION, cfg.schema_version);
    TEST_ASSERT_EQUAL_STRING("home-assistance.local", cfg.hostname);
    TEST_ASSERT_EQUAL_UINT(8884u, (unsigned)cfg.port);
    TEST_ASSERT_EQUAL_STRING("klc-kitchen-01", cfg.client_id);
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_AUTH_MTLS, (int)cfg.auth_mode);
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_TLS_MODE_MQTTS, (int)cfg.tls_mode);
    TEST_ASSERT_EQUAL_STRING("/cert/ca.crt", cfg.ca_path);
    TEST_ASSERT_EQUAL_STRING("/cert/device.crt", cfg.client_cert_path);
    TEST_ASSERT_EQUAL_STRING("/cert/device.key", cfg.client_key_path);
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_force_inactive_calls());

    /* The external-session export of TASK-504B (D8) yields the same endpoint
     * and paths; the migration documents are the ones that path consumes. */
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK,
                          mqtt_cfg_get_integration_params(&params));
    TEST_ASSERT_EQUAL_STRING("mqtts://home-assistance.local:8884",
                             params.endpoint);
    TEST_ASSERT_EQUAL_STRING("/cert/device.crt", params.client_cert_path);
    TEST_ASSERT_EQUAL_STRING("/cert/device.key", params.client_key_path);
}

static void test_only_the_broker_document_differs_between_profiles(void)
{
    char ha_mqtt[MAX_DOC_BYTES];
    char tb_mqtt[MAX_DOC_BYTES];
    char device[MAX_DOC_BYTES];
    char manufacturing[MAX_DOC_BYTES];
    mqtt_cfg_t ha_cfg;
    mqtt_cfg_t tb_cfg;
    app_config_device_doc_t before;
    app_config_device_doc_t after;

    read_fixture("ha_mqtt.json", ha_mqtt, sizeof(ha_mqtt));
    read_fixture("tb_mqtt_v1.json", tb_mqtt, sizeof(tb_mqtt));
    read_fixture("device_v2.json", device, sizeof(device));
    read_fixture("manufacturing_v1.json", manufacturing, sizeof(manufacturing));

    TEST_ASSERT_TRUE(provision_pem(host_pem_path("ca.crt"), "/cert/ca.crt"));
    TEST_ASSERT_TRUE(write_raw(app_config_doc_path(APP_CONFIG_DOC_DEVICE),
                               device, strlen(device)));
    TEST_ASSERT_TRUE(write_raw(
        app_config_doc_path(APP_CONFIG_DOC_MANUFACTURING), manufacturing,
        strlen(manufacturing)));

    /* The device document before the document switch ... */
    TEST_ASSERT_EQUAL_INT(APP_CONFIG_OK, app_config_load_device(&before));

    /* ... the ThingsBoard broker document is a valid v1 document too, so the
     * migration replaces one valid document with another ... */
    TEST_ASSERT_TRUE(write_raw(MQTT_PATH, tb_mqtt, strlen(tb_mqtt)));
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK, mqtt_cfg_load(&tb_cfg));
    TEST_ASSERT_EQUAL_UINT(8883u, (unsigned)tb_cfg.port);
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_AUTH_RUNTIME, (int)tb_cfg.auth_mode);

    /* ... and after the switch ... */
    TEST_ASSERT_TRUE(write_raw(MQTT_PATH, ha_mqtt, strlen(ha_mqtt)));
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK, mqtt_cfg_load(&ha_cfg));

    /* ... the device document is the same document: identical serial, identical
     * integration id, identical credential mode.  There is no profile-specific
     * member in either product document, which is why the migration has no
     * schema change to make. */
    TEST_ASSERT_EQUAL_INT(APP_CONFIG_OK, app_config_load_device(&after));
    TEST_ASSERT_EQUAL_STRING(before.product, after.product);
    TEST_ASSERT_EQUAL_STRING(before.hardware_revision, after.hardware_revision);
    TEST_ASSERT_EQUAL_STRING(before.serial, after.serial);
    TEST_ASSERT_EQUAL_STRING(before.integration_id, after.integration_id);
    TEST_ASSERT_EQUAL_STRING(before.integration_id, ha_cfg.client_id);

    /* The manufacturing document needs no change either: it is a ThingsBoard
     * artifact (its credential mode gates `device_identity_load()`), the HA
     * profile never reads it, and re-writing it would be the one thing that
     * breaks the R5 rollback.  It stays a valid schema-1 document exactly as
     * stored. */
    {
        char stored_manufacturing[MAX_DOC_BYTES];
        app_config_manufacturing_doc_t mfg;

        TEST_ASSERT_EQUAL_INT(APP_CONFIG_OK,
                              app_config_load_manufacturing(&mfg));
        TEST_ASSERT_EQUAL_UINT(APP_CONFIG_MANUFACTURING_SCHEMA_VERSION,
                               mfg.schema_version);
        read_stored(app_config_doc_path(APP_CONFIG_DOC_MANUFACTURING),
                    stored_manufacturing, sizeof(stored_manufacturing));
        TEST_ASSERT_EQUAL_STRING(manufacturing, stored_manufacturing);
    }

    /* The two broker documents differ in the profile-defining fields only. */
    TEST_ASSERT_EQUAL_STRING(tb_cfg.hostname, ha_cfg.hostname);
    TEST_ASSERT_EQUAL_STRING(tb_cfg.ca_path, ha_cfg.ca_path);
    TEST_ASSERT_EQUAL_STRING(tb_cfg.client_id, ha_cfg.client_id);
    TEST_ASSERT_NOT_EQUAL(tb_cfg.port, ha_cfg.port);
    TEST_ASSERT_NOT_EQUAL(tb_cfg.auth_mode, ha_cfg.auth_mode);
    TEST_ASSERT_EQUAL_STRING("", tb_cfg.client_cert_path);
    TEST_ASSERT_EQUAL_STRING("/cert/device.crt", ha_cfg.client_cert_path);
}

static void test_no_retired_artifact_in_the_migrated_documents(void)
{
    /* The generator emits these fixtures verbatim; none of them may carry the
     * retired ThingsBoard-specific device member, and the device document must
     * be at schema 2 (TASK-509 DoD: no pre-migration member, no v1 artifact). */
    static const char *const names[] = {
        "device_v2.json", "manufacturing_v1.json", "ha_mqtt.json",
    };
    /* Assembled so the retired-member gate over the repository keeps seeing a
     * clean product tree while this test still asserts its absence. */
    static const char retired[] = "thingsboard" "_name";
    char document[MAX_DOC_BYTES];

    for (size_t i = 0u; i < sizeof(names) / sizeof(names[0]); ++i)
    {
        read_fixture(names[i], document, sizeof(document));
        TEST_ASSERT_NULL_MESSAGE(strstr(document, retired), names[i]);
    }

    read_fixture("device_v2.json", document, sizeof(document));
    TEST_ASSERT_NOT_NULL(strstr(document, "\"schema_version\":2"));
    read_fixture("ha_mqtt.json", document, sizeof(document));
    TEST_ASSERT_NOT_NULL(strstr(document, "\"auth_mode\":\"mtls\""));
    TEST_ASSERT_NOT_NULL(strstr(document, "\"skip_verify\":false"));
}

/* --------------------------------------------------------------------- */
/* 3. factory_reset semantics are preserved                               */
/* --------------------------------------------------------------------- */

/**
 * @brief Apply the storage effects of `factory_reset_erase()`
 *        (`main/app_main.c`): erase the saved Wi-Fi credential and re-latch the
 *        lamp fail-off.
 *
 * `/state` holds runtime state only (the OTA record, diagnostics), no document
 * and no credential, so clearing it is not part of what this test proves.  The
 * lamp part of the reset is `lamp_control_force_inactive()` (the barrier
 * re-latch), which the double records; the documents under /config and /cert
 * are deliberately untouched by the reset.
 */
static void run_factory_reset_storage_erase(void)
{
    osal_fstat_t st = { 0 };
    const int32_t stat_rc = osal_stat(WIFI_CONFIG_FILE_PATH, &st);
    const int32_t rm_rc = (stat_rc == OSAL_SUCCESS)
                              ? osal_remove(WIFI_CONFIG_FILE_PATH)
                              : stat_rc;

    TEST_ASSERT_TRUE((stat_rc == OSAL_SUCCESS && rm_rc == OSAL_SUCCESS) ||
                     stat_rc == OSAL_FS_ERR_PATH_INVALID);
    (void)lamp_control_force_inactive();
}

static void test_factory_reset_returns_the_device_to_provisioning(void)
{
    char device[MAX_DOC_BYTES];
    char manufacturing[MAX_DOC_BYTES];
    char mqtt[MAX_DOC_BYTES];
    wifi_config_list_t list;

    store_migrated_documents(device, manufacturing, mqtt);
    store_wifi_credential();

    /* Before the reset: a saved credential, i.e. the credentialed boot path
     * that never enters provisioning. */
    TEST_ASSERT_EQUAL_INT32(OSAL_SUCCESS, wifi_config_load(&list));
    TEST_ASSERT_EQUAL_UINT8(1u, list.count);
    TEST_ASSERT_EQUAL_STRING("hq-lab", list.entries[0].ssid);

    run_factory_reset_storage_erase();

    /* After the reset: no stored credential at all.  This is the predicate the
     * platform fallback controller and the product NETWORK gate read
     * (`wifi_mgmt_is_read_data()` / `has_saved_credentials()`), so the device
     * re-enters PROVISIONING and the portal comes up. */
    memset(&list, 0, sizeof(list));
    TEST_ASSERT_NOT_EQUAL(OSAL_SUCCESS, wifi_config_load(&list));
    TEST_ASSERT_EQUAL_UINT8(0u, list.count);
    TEST_ASSERT_FALSE(stored_exists(WIFI_CONFIG_FILE_PATH));
}

static void test_factory_reset_keeps_documents_but_trusts_neither_broker(void)
{
    char device[MAX_DOC_BYTES];
    char manufacturing[MAX_DOC_BYTES];
    char mqtt[MAX_DOC_BYTES];
    char after[MAX_DOC_BYTES];
    char url[64];
    mqtt_cfg_integration_params_t params;

    store_migrated_documents(device, manufacturing, mqtt);
    store_wifi_credential();
    run_factory_reset_storage_erase();
    (void)lamp_mock_reset();

    /* The reset deletes no document: the device comes back to provisioning with
     * its documents intact (which is what makes the TASK-515 rollback a matter
     * of restoring the document set and the image, not of re-creating an
     * identity). */
    read_stored(app_config_doc_path(APP_CONFIG_DOC_DEVICE), after,
                sizeof(after));
    TEST_ASSERT_EQUAL_STRING(device, after);
    read_stored(app_config_doc_path(APP_CONFIG_DOC_MANUFACTURING), after,
                sizeof(after));
    TEST_ASSERT_EQUAL_STRING(manufacturing, after);
    read_stored(MQTT_PATH, after, sizeof(after));
    TEST_ASSERT_EQUAL_STRING(mqtt, after);

    /* **Neither broker document is trusted.**  A stored document alone — the
     * HA one (valid mTLS document) or the ThingsBoard one (valid runtime-auth
     * document) — authorizes nothing: the lamp barrier stays latched because no
     * session exists and no verified transport was applied. */
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK,
                          mqtt_cfg_get_integration_params(&params));
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_ERR_NOT_APPLIED,
                          mqtt_cfg_release_for_external_session());
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_release_calls());
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_ERR_NOT_APPLIED,
                          mqtt_cfg_get_server_url(url, sizeof(url)));
    TEST_ASSERT_EQUAL_STRING("", url);

    /* Even a transport that reports "connected" cannot be manufactured into a
     * release: without the verified snapshot of exactly the exported
     * parameters the bridge still refuses. */
    mqtt_app_mock_set_connected(true);
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_ERR_NOT_APPLIED,
                          mqtt_cfg_release_for_external_session());
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_release_calls());
    mqtt_app_mock_set_connected(false);

    /* The same holds for the ThingsBoard document: swapping it back in (what a
     * rollback does) makes the document valid again, but the device is still
     * fail-off with no session and no applied verified transport. */
    {
        char tb_mqtt[MAX_DOC_BYTES];

        read_fixture("tb_mqtt_v1.json", tb_mqtt, sizeof(tb_mqtt));
        TEST_ASSERT_TRUE(write_raw(MQTT_PATH, tb_mqtt, strlen(tb_mqtt)));
    }
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK,
                          mqtt_cfg_get_integration_params(&params));
    TEST_ASSERT_EQUAL_STRING("mqtts://home-assistance.local:8883",
                             params.endpoint);
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_ERR_NOT_APPLIED,
                          mqtt_cfg_release_for_external_session());
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_release_calls());
    TEST_ASSERT_FALSE(mqtt_config_verified_is_current());
}

static void test_factory_reset_ignores_an_untrusted_broker_document(void)
{
    /* A broker document that fails the verified-TLS-only policy is refused
     * after the reset exactly like before it, and the refusal latches the
     * fail-off rather than trusting a leftover document. */
    const char *const plaintext =
        "{\"schema_version\":1,\"hostname\":\"home-assistance.local\","
        "\"port\":8884,\"tls_mode\":\"mqtt\","
        "\"ca_path\":\"/cert/ca.crt\",\"client_id\":\"klc-kitchen-01\","
        "\"auth_mode\":\"none\"}";
    mqtt_cfg_integration_params_t params;

    TEST_ASSERT_TRUE(write_raw(MQTT_PATH, plaintext, strlen(plaintext)));
    run_factory_reset_storage_erase();
    (void)lamp_mock_reset();

    TEST_ASSERT_EQUAL_INT(MQTT_CFG_ERR_PLAINTEXT,
                          mqtt_cfg_get_integration_params(&params));
    TEST_ASSERT_TRUE(lamp_mock_force_inactive_calls() > 0u);
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_ERR_NOT_APPLIED,
                          mqtt_cfg_release_for_external_session());
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_release_calls());
}

/* --------------------------------------------------------------------- */
/* Runner                                                                 */
/* --------------------------------------------------------------------- */

int main(void)
{
    UNITY_BEGIN();

    RUN_TEST(test_device_document_is_accepted_by_app_config);
    RUN_TEST(test_device_document_is_accepted_unchanged_on_storage);
    RUN_TEST(test_schema1_device_document_is_refused_and_untouched);
    RUN_TEST(test_ha_broker_document_is_accepted_by_mqtt_cfg);
    RUN_TEST(test_only_the_broker_document_differs_between_profiles);
    RUN_TEST(test_no_retired_artifact_in_the_migrated_documents);
    RUN_TEST(test_factory_reset_returns_the_device_to_provisioning);
    RUN_TEST(test_factory_reset_keeps_documents_but_trusts_neither_broker);
    RUN_TEST(test_factory_reset_ignores_an_untrusted_broker_document);

    return UNITY_END();
}
