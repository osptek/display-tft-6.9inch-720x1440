# SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
#
# SPDX-License-Identifier: LicenseRef-Espressif-Modified-MIT

# Source checkouts may have a worktree-specific directory name. Registry
# packages omit the compiler source and use the canonical component name.
set(gsp_component esp-gsp)
get_filename_component(gsp_source_root "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
if(EXISTS "${gsp_source_root}/tools/gspc/Cargo.toml")
    get_filename_component(gsp_component "${gsp_source_root}" NAME)
endif()

idf_component_register(
    SRCS "app_main.c" "industrial_ui.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES ${gsp_component} esp_timer esp_lcd hw_init
)

# The industrial scene is authored for the logical 1440x720 landscape
# orientation. 90/270 rotate it into the native 720x1440 portrait panel.
if(NOT (CONFIG_EXAMPLE_DISPLAY_ROTATION_90 OR CONFIG_EXAMPLE_DISPLAY_ROTATION_270))
    message(FATAL_ERROR
        "industrial_panel scene requires landscape rotation (90 or 270)")
endif()

# gsp_add_bundle compiles the scene with gspc at build time, embeds the
# bundle (bundle_start/_end) and exposes the generated headers — no committed
# artifacts, no manual regenerate step.
set(industrial_scene ../scenes/industrial.json)

set(industrial_pixel_format rgb565)
if(GSP_RGB888)
    set(industrial_pixel_format rgb888)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE GSP_RGB888=1)
endif()

gsp_add_bundle(${COMPONENT_LIB}
    SCENES ${industrial_scene}
    PIXEL_FORMAT ${industrial_pixel_format})
