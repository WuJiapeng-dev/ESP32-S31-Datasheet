set(src_dirs
            LED
            TIMG)

set(include_dirs
            LED
            TIMG)

set(requires
            esp_driver_gpio
            esp_driver_gptimer
            esp_timer
            led_strip
            )

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})

component_compile_options(-ffast-math -O3 -Wno-error=format=-Wno-format)