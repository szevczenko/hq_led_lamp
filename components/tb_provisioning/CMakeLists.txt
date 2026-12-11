# Bootstrap ThingsBoard enrollment and one-shot credential commit.
#
# Profile membership (TASK-506): bootstrap enrollment is a ThingsBoard
# mechanism (the platform `/provision/response` protocol), so the component is
# part of the ThingsBoard image only.  The Home Assistant profile installs its
# client certificate through the provisioning channel (D6) and has no bootstrap
# document, and `main/CMakeLists.txt` requests this component from the
# ThingsBoard session source only.  Without a registration ESP-IDF neither
# builds nor links it, and no profile resolves a requirement for it.
#
# ESP-IDF evaluates this file once in script mode while expanding component
# requirements, before the generated Kconfig variables are loaded;
# cmake/configure.cmake exports the fragment path in HQ_CONFIG_CMAKE.

if(NOT DEFINED CONFIG_HQ_INTEGRATION_THINGSBOARD AND DEFINED ENV{HQ_CONFIG_CMAKE})
    include("$ENV{HQ_CONFIG_CMAKE}")
endif()

if(NOT CONFIG_HQ_INTEGRATION_THINGSBOARD)
    return()
endif()

idf_component_register(
    SRCS "tb_provisioning.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES hq_osal json hq_thingsboard
)
