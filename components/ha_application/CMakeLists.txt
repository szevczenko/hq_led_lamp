# ha_application — Home Assistant application logic: the state document and
# the command side (TASK-504 / TASK-504A)
#
# ESP-IDF component registration.  The component is the Home Assistant
# counterpart of `tb_application` without its desired-state synchronization
# (Home Assistant has none): the device owns the lamp state, and all this layer
# owes the platform is the state document the discovery templates read, plus
# the answers to the two commands of the platform light entity.
#
#   - `hq_integration` is the header-only integration contract; the module
#     includes only `hq_integration.h` and reaches the implementation through
#     the operations table handed to init() (publish state, status), so it never
#     opens an MQTT connection and never names a broker topic.  The contract
#     header is part of this component's public API (`ha_application.h`
#     includes it), so it is a public requirement,
#   - `lamp_control` supplies the applied lamp state the document reports and
#     the apply/fail-off operations a command uses,
#   - `hq_osal` (mutex + monotonic clock + logging) and `json` (cJSON, the
#     strict command-payload codec) are implementation-only.
#
# Profile membership: the component belongs to the Home Assistant image.  ESP-IDF
# discovers every directory under `components/`, so the profile gate has to live
# here — an unconditional idf_component_register() would put the component into
# both build closures.  Without a registration ESP-IDF neither builds nor links
# the component, and `main/CMakeLists.txt` only requires it from the Home
# Assistant session (TASK-506), so no profile ever resolves an unregistered
# requirement.
#
# ESP-IDF evaluates this file once in script mode while expanding component
# requirements, before the generated Kconfig variables are loaded;
# cmake/configure.cmake exports the fragment path in HQ_CONFIG_CMAKE, exactly
# like main/CMakeLists.txt relies on.

if(NOT DEFINED CONFIG_HQ_INTEGRATION_HOMEASSISTANT AND DEFINED ENV{HQ_CONFIG_CMAKE})
    include("$ENV{HQ_CONFIG_CMAKE}")
endif()

if(NOT CONFIG_HQ_INTEGRATION_HOMEASSISTANT)
    return()
endif()

idf_component_register(
    SRCS "ha_application.c"
    INCLUDE_DIRS "include"
    REQUIRES hq_integration
    PRIV_REQUIRES lamp_control hq_osal json
)
