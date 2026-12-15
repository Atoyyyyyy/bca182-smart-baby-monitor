# PlatformIO pre-script: enable the Cortex-M4F hardware FPU.
# The stm32cube builder only passes -mthumb -mcpu=cortex-m4 (soft float), but the
# FreeRTOS ARM_CM4F port requires hard-float. Flags must reach compile, assemble
# and link steps so the matching newlib multilib is selected.
Import("env")  # noqa: F821  (SCons global)

FPU = ["-mfloat-abi=hard", "-mfpu=fpv4-sp-d16"]

env.Append(  # noqa: F821
    CCFLAGS=FPU,
    ASFLAGS=FPU,
    ASPPFLAGS=FPU,
    LINKFLAGS=FPU,
)
