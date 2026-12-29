idf_component_register(SRCS "hooks.c" PRIV_REQUIRES hal soc esp_rom)
# The bootloader Kconfig excludes the main application component.
file(STRINGS "${SDKCONFIG}" core_board REGEX "^CONFIG_SYNC_BOARD_CORE=y$")
if(core_board)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CONFIG_SYNC_BOARD_CORE=1)
endif()
