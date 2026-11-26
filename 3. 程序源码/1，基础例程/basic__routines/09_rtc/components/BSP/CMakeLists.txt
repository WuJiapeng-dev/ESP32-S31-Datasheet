set(src_dirs
            LCD
            LED
            RTC
            )

set(include_dirs
            LCD
            LED
            RTC
            )

set(requires
            esp_driver_gpio
            esp_lcd
            led_strip
            )

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})

component_compile_options(-ffast-math -O3 -Wno-error=format=-Wno-format)