/* CMSIS VIO mapping for the MCB54110 board.
 * VIO LEDs 0-3 use P1_7..P1_10; LEDs 4-7 use I2C4 expander P1_0..P1_3.
 * VIO buttons 0-2 use WAKEUP (P0_24), ISP1 (P0_4), and ISP0 (P0_31).
 * VIO analog input 0 reads the potentiometer on ADC0 channel 1 (P0_30).
 */
#include "Driver_I2C.h"
#include "chip.h"
#include "cmsis_vio.h"

#define IOEXP_ADDR 0x74U
#define IOEXP_OUTPUT 0x03U
#define IOEXP_CONFIG 0x07U
#define LED_PIN_CONFIG (IOCON_FUNC0 | IOCON_DIGITAL_EN | IOCON_INPFILT_OFF)
#define BUTTON_PIN_CONFIG                                                      \
  (IOCON_FUNC0 | IOCON_MODE_PULLUP | IOCON_DIGITAL_EN | IOCON_INPFILT_OFF)
#define ADC_PIN_CONFIG (IOCON_FUNC0 | IOCON_ANALOG_EN | IOCON_INPFILT_OFF)

extern ARM_DRIVER_I2C Driver_I2C4;
static const uint8_t led_pin[4] = {7U, 8U, 9U, 10U};
static const uint8_t button_pin[3] = {24U, 4U, 31U};
static uint8_t expander_output = 0xFFU;

/* Read an expander register with a repeated-start I2C transaction. */
static int32_t expander_read(uint8_t reg, uint8_t *value) {
  Driver_I2C4.MasterTransmit(IOEXP_ADDR, &reg, 1U, true);
  while (Driver_I2C4.GetStatus().busy) {
  }
  if (Driver_I2C4.GetDataCount() != 1)
    return -1;
  Driver_I2C4.MasterReceive(IOEXP_ADDR, value, 1U, false);
  while (Driver_I2C4.GetStatus().busy) {
  }
  return Driver_I2C4.GetDataCount() == 1 ? 0 : -1;
}

static void expander_write(uint8_t reg, uint8_t value) {
  uint8_t data[2] = {reg, value};
  Driver_I2C4.MasterTransmit(IOEXP_ADDR, data, 2U, false);
  while (Driver_I2C4.GetStatus().busy) {
  }
}

void vioInit(void) {
  uint32_t i;
  uint8_t config;

  Chip_Clock_EnablePeriphClock(SYSCON_CLOCK_IOCON);
  Chip_Clock_EnablePeriphClock(SYSCON_CLOCK_GPIO0);
  Chip_Clock_EnablePeriphClock(SYSCON_CLOCK_GPIO1);
  /* The board LEDs are active low, so drive the GPIO pins high before
   * changing their direction to outputs. */
  for (i = 0U; i < 4U; ++i) {
    Chip_IOCON_PinMuxSet(LPC_IOCON, 1U, led_pin[i], LED_PIN_CONFIG);
    Chip_GPIO_SetPinState(LPC_GPIO, 1U, led_pin[i], true);
    Chip_GPIO_SetPinDIROutput(LPC_GPIO, 1U, led_pin[i]);
  }
  /* Buttons are active low and use internal pull-ups. */
  for (i = 0U; i < 3U; ++i) {
    Chip_IOCON_PinMuxSet(LPC_IOCON, 0U, button_pin[i], BUTTON_PIN_CONFIG);
    Chip_GPIO_SetPinDIRInput(LPC_GPIO, 0U, button_pin[i]);
  }
  Driver_I2C4.Initialize(NULL);
  Driver_I2C4.PowerControl(ARM_POWER_FULL);
  Driver_I2C4.Control(ARM_I2C_BUS_SPEED, ARM_I2C_BUS_SPEED_FAST);
  Driver_I2C4.Control(ARM_I2C_BUS_CLEAR, 0U);
  /* Preserve the other expander pins while making its lower four bits
   * LED outputs and driving them high (off). */
  if (expander_read(IOEXP_CONFIG, &config) == 0) {
    expander_write(IOEXP_CONFIG, config & (uint8_t)~0x0FU);
  }
  if (expander_read(IOEXP_OUTPUT, &expander_output) == 0) {
    expander_output |= 0x0FU;
    expander_write(IOEXP_OUTPUT, expander_output);
  }

  /* Sequence A samples the potentiometer without an interrupt. */
  Chip_IOCON_PinMuxSet(LPC_IOCON, 0U, 30U, ADC_PIN_CONFIG);
  Chip_ADC_Init(LPC_ADC, ADC_CR_RESOL(3) | ADC_CR_CLKDIV(0));
  Chip_ADC_SetSequencerBits(LPC_ADC, ADC_SEQA_IDX,
                            ADC_SEQ_CTRL_SEQ_ENA | ADC_SEQ_CTRL_CHANNEL_EN(1));
  Chip_ADC_Calibration(LPC_ADC);
}

void vioSetSignal(uint32_t mask, uint32_t signal) {
  uint32_t i;
  /* VIO bit i maps to LED i. A set signal bit turns its LED on. */
  for (i = 0U; i < 4U; ++i) {
    if ((mask & (1UL << i)) != 0U) {
      Chip_GPIO_SetPinState(LPC_GPIO, 1U, led_pin[i],
                            (signal & (1UL << i)) == 0U);
    }
  }
  for (i = 4U; i < 8U; ++i) {
    if ((mask & (1UL << i)) != 0U) {
      if ((signal & (1UL << i)) != 0U)
        expander_output &= (uint8_t)~(1U << (i - 4U));
      else
        expander_output |= (uint8_t)(1U << (i - 4U));
      expander_write(IOEXP_OUTPUT, expander_output);
    }
  }
}

uint32_t vioGetSignal(uint32_t mask) {
  uint32_t i;
  uint32_t value = 0U;
  /* Convert active-low GPIO levels to active-high VIO button bits. */
  for (i = 0U; i < 3U; ++i) {
    if (!Chip_GPIO_GetPinState(LPC_GPIO, 0U, button_pin[i]))
      value |= 1UL << i;
  }
  return value & mask;
}

void vioSetValue(uint32_t id, int32_t value) {
  /* This board exposes no analog output through VIO. */
  (void)id;
  (void)value;
}

int32_t vioGetValue(uint32_t id) {
  uint32_t data;
  uint32_t timeout;
  if (id != vioAIN0)
    return 0;
  Chip_ADC_StartSequencer(LPC_ADC, ADC_SEQA_IDX);
  /* Poll for one 12-bit conversion, with a bound in case the ADC stalls. */
  for (timeout = 0U; timeout < 100000U; ++timeout) {
    data = Chip_ADC_GetGlobalDataReg(LPC_ADC, ADC_SEQA_IDX);
    if ((data & ADC_SEQ_GDAT_DATAVALID) != 0U) {
      return (int32_t)((data & ADC_SEQ_GDAT_RESULT_MASK) >>
                       ADC_SEQ_GDAT_RESULT_BITPOS);
    }
  }
  return 0;
}
