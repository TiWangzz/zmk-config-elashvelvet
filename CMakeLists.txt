# Velvet 本地模块：把轨迹球位移转换成方向键
if(CONFIG_ZMK_INPUT_PROCESSOR_XY_ARROW)
  target_sources(app PRIVATE
    src/xy_arrow_settings.c
    src/input_processor_xy_arrow.c
    src/behavior_xy_arrow_threshold.c
  )
endif()
