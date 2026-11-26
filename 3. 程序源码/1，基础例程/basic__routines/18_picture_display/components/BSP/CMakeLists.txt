set(src_dirs
            KEY
            LCD
            LED
            SDMMC
            )

set(include_dirs
            KEY
            LCD
            LED
            SDMMC
            )

set(requires
            esp_driver_gpio
            esp_lcd
            led_strip
            esp_driver_sdmmc
            sdmmc
            fatfs
            )

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})

component_compile_options(-ffast-math -O3 -Wno-error=format=-Wno-format)