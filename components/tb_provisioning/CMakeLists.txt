# Bootstrap ThingsBoard enrollment and one-shot credential commit.
idf_component_register(
    SRCS "tb_provisioning.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES hq_osal json hq_thingsboard
)
