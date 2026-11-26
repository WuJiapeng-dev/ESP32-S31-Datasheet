set(src_dirs
            LCD
            LED
            KEY
            RNG
            )

set(include_dirs
            LCD
            LED
            KEY
            RNG
            )

set(requires
            esp_driver_gpio
            esp_lcd
            led_strip
            esp_common
            )

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})

component_compile_options(-ffast-math -O3 -Wno-error=format=-Wno-format)