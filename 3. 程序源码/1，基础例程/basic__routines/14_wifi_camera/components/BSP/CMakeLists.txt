set(src_dirs
            LED
            MYIIC
            )

set(include_dirs
            LED
            MYIIC
            )

set(requires
            esp_driver_gpio
            esp_common
            esp_driver_i2c
            led_strip
            )

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})

component_compile_options(-ffast-math -O3)
