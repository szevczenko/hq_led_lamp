# device_identity — access-token device identity (TASK-111)
#
# ESP-IDF component registration.  The component loads the validated
# ThingsBoard access token and stable client ID from the bounded identity
# record /config/identity.json, gated on the validated manufacturing
# record, and exposes them through the stable client-ID and token-provider
# interfaces.  Every load failure forces the lamp output inactive.
#
# Dependency policy:
#   - `app_config` (validated manufacturing/configuration records) is used
#     only by the load path; no app_config type appears in the public
#     header.
#   - `hq_osal` (file I/O) and `json` (cJSON strict-schema parsing) are
#     implementation-only.
#   - `lamp_control` (fail-off) is used only by the implementation.
# All are private: product-domain modules depend only on
# include/device_identity.h.
#
# Profile membership (TASK-506): the token record is a ThingsBoard credential.
# The component itself belongs to both images - `mqtt_cfg` links it for the
# `access_token` authentication mode and the Home Assistant profile simply
# never loads a token (it identifies the device by the schema-2 `device.json`
# `integration_id` plus its mTLS client certificate) - but its storage half
# (`tb_identity`) lives in `hq_thingsboard`, so it is only compiled and only
# requested when that integration is built.  `DEVICE_IDENTITY_HAS_TOKEN_STORE`
# tells the facade which half to compile.
#
# ESP-IDF evaluates this file once in script mode while expanding component
# requirements, before the generated Kconfig variables are loaded;
# cmake/configure.cmake exports the fragment path in HQ_CONFIG_CMAKE, so the
# early pass selects the same requirements as the real build.

if(NOT DEFINED CONFIG_HQ_INTEGRATION_THINGSBOARD AND DEFINED ENV{HQ_CONFIG_CMAKE})
    include("$ENV{HQ_CONFIG_CMAKE}")
endif()

if(CONFIG_HQ_INTEGRATION_THINGSBOARD)
    set(KLC_IDENTITY_REQUIRES hq_thingsboard)
    set(KLC_IDENTITY_HAS_TOKEN_STORE 1)
else()
    # No ThingsBoard integration: no token provider, no `tb_identity` record.
    # `mqtt_cfg` still resolves `device_identity_token()` (an `access_token`
    # document is a ThingsBoard mode) and correctly receives "not loaded".
    set(KLC_IDENTITY_REQUIRES "")
    set(KLC_IDENTITY_HAS_TOKEN_STORE 0)
endif()

idf_component_register(
    SRCS "device_identity_facade.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES hq_osal json app_config lamp_control ${KLC_IDENTITY_REQUIRES}
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE
    DEVICE_IDENTITY_HAS_TOKEN_STORE=${KLC_IDENTITY_HAS_TOKEN_STORE})