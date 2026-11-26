
set(src_dirs
            LED
            SPILCD
			MYIIC
            TOUCH)

set(include_dirs
            LED
            SPILCD
			MYIIC
            TOUCH)

set(requires
            esp_driver_gpio
            esp_lcd
			esp_lcd_st7796
            led_strip
			)

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})

component_compile_options(-ffast-math -O3 -Wno-error=format -Wno-format)
