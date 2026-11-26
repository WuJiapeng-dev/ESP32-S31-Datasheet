set(src_dirs
            LED
            ESPTIMER
            )

set(include_dirs
            LED
            ESPTIMER
            )

set(requires
            esp_driver_gpio
            led_strip
            esp_timer
            )

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})

component_compile_options(-ffast-math -O3 -Wno-error=format=-Wno-format)