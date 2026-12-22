// STM32L431 start-up: vector table, Reset_Handler (copy .data, zero .bss,
// run constructors, main). No CMSIS. IRQ numbers: RM0394 Table 46 (84 lines).
#include <cstdint>

extern "C" {
extern std::uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
extern void (*__preinit_array_start[])();
extern void (*__preinit_array_end[])();
extern void (*__init_array_start[])();
extern void (*__init_array_end[])();
int main();

void Reset_Handler();
void Default_Handler();

// Weak aliases: a driver that needs an interrupt defines the strong symbol.
#define KND_WEAK_IRQ(name) void name() __attribute__((weak, alias("Default_Handler")))
KND_WEAK_IRQ(NMI_Handler);
KND_WEAK_IRQ(HardFault_Handler);
KND_WEAK_IRQ(MemManage_Handler);
KND_WEAK_IRQ(BusFault_Handler);
KND_WEAK_IRQ(UsageFault_Handler);
KND_WEAK_IRQ(SVC_Handler);
KND_WEAK_IRQ(DebugMon_Handler);
KND_WEAK_IRQ(PendSV_Handler);
KND_WEAK_IRQ(SysTick_Handler);
KND_WEAK_IRQ(EXTI0_IRQHandler);
KND_WEAK_IRQ(EXTI1_IRQHandler);
KND_WEAK_IRQ(EXTI4_IRQHandler);
KND_WEAK_IRQ(EXTI9_5_IRQHandler);
KND_WEAK_IRQ(EXTI15_10_IRQHandler);
KND_WEAK_IRQ(USART1_IRQHandler);
KND_WEAK_IRQ(USART2_IRQHandler);
KND_WEAK_IRQ(FLASH_IRQHandler);
KND_WEAK_IRQ(LPTIM1_IRQHandler);
#undef KND_WEAK_IRQ

using Handler = void (*)();

__attribute__((section(".isr_vector"), used)) const Handler g_vectors[16 + 84] = {
    reinterpret_cast<Handler>(&_estack),
    Reset_Handler,
    NMI_Handler,
    HardFault_Handler,
    MemManage_Handler,
    BusFault_Handler,
    UsageFault_Handler,
    nullptr, nullptr, nullptr, nullptr,
    SVC_Handler,
    DebugMon_Handler,
    nullptr,
    PendSV_Handler,
    SysTick_Handler,
    // IRQ 0..
    Default_Handler,     // 0  WWDG
    Default_Handler,     // 1  PVD_PVM
    Default_Handler,     // 2  TAMP_STAMP
    Default_Handler,     // 3  RTC_WKUP
    FLASH_IRQHandler,    // 4  FLASH
    Default_Handler,     // 5  RCC
    EXTI0_IRQHandler,    // 6  EXTI0  (PA0 Up)
    EXTI1_IRQHandler,    // 7  EXTI1  (PA1 Select)
    Default_Handler,     // 8  EXTI2
    Default_Handler,     // 9  EXTI3
    EXTI4_IRQHandler,    // 10 EXTI4  (PA4 Down)
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,  // 11..14 DMA1
    Default_Handler, Default_Handler, Default_Handler,                   // 15..17 DMA1
    Default_Handler,     // 18 ADC1
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,  // 19..22 CAN1
    EXTI9_5_IRQHandler,  // 23 EXTI9_5 (PA5 VBUS, PA7 Hall)
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,  // 24..27 TIM1/15/16
    Default_Handler, Default_Handler, Default_Handler,                   // 28..30 TIM2, -, -
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,  // 31..34 I2C1/2
    Default_Handler, Default_Handler,                                    // 35..36 SPI1/2
    USART1_IRQHandler,   // 37 USART1
    USART2_IRQHandler,   // 38 USART2 (IR)
    Default_Handler,       // 39 USART3
    EXTI15_10_IRQHandler,  // 40 EXTI15_10 (PC13 clock INT, only when alarm wake is switched on)
    // 41..64: unused here.
    Default_Handler, Default_Handler, Default_Handler, Default_Handler, Default_Handler,
    Default_Handler, Default_Handler, Default_Handler, Default_Handler, Default_Handler,
    Default_Handler, Default_Handler, Default_Handler, Default_Handler, Default_Handler,
    Default_Handler, Default_Handler, Default_Handler, Default_Handler, Default_Handler,
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,
    LPTIM1_IRQHandler,   // 65 LPTIM1 (sleep timer)
    // 66..83: unused here.
    Default_Handler, Default_Handler, Default_Handler, Default_Handler, Default_Handler,
    Default_Handler, Default_Handler, Default_Handler, Default_Handler, Default_Handler,
    Default_Handler, Default_Handler, Default_Handler, Default_Handler, Default_Handler,
    Default_Handler, Default_Handler, Default_Handler,
};

void Reset_Handler() {
  // Data and BSS (word aligned by the linker script).
  std::uint32_t* src = &_sidata;
  for (std::uint32_t* dst = &_sdata; dst < &_edata;) *dst++ = *src++;
  for (std::uint32_t* dst = &_sbss; dst < &_ebss;) *dst++ = 0U;
  // FPU on before any constructor might use it.
  *reinterpret_cast<volatile std::uint32_t*>(0xE000ED88U) |= (0xFU << 20);
  __asm volatile("dsb\n isb" ::: "memory");
  for (auto** f = __preinit_array_start; f < __preinit_array_end; ++f) (*f)();
  for (auto** f = __init_array_start; f < __init_array_end; ++f) (*f)();
  (void)main();
  for (;;) {
  }
}

// Unexpected interrupt or fault: stop here (a debugger shows where). The
// security GPIOs keep their last state; COMMS_EN/USB_EN have pull-downs and
// the watchdog is not used in v1.
void Default_Handler() {
  for (;;) {
  }
}
}
