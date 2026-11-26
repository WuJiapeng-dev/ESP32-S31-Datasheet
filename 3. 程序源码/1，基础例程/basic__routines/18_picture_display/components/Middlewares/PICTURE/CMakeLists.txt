list(APPEND srcs    bmp.c
                    gif.c
                    jpeg.c
                    piclib.c
                    png.c
                    pngle.c
                    )

idf_component_register(SRCS "gif.c" "png.c" "piclib.c" "jpeg.c" "bmp.c" "${srcs}"
                    INCLUDE_DIRS "."
                    REQUIRES BSP
                             MYFATFS
                             PPA
                             esp_driver_jpeg
                             fatfs
                             )