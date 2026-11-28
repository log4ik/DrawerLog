#include "product.h"
#include "board.h"
static volatile bus_status_t bus_state;
static uint8_t *bus_data, bus_addr, bus_reg, bus_byte;
static unsigned bus_length, bus_index, bus_bit, bus_phase, bus_operation;
static bool bus_read, bus_receiving;
static uint32_t edge_at;
static bus_status_t bus_result;
static void wire_pin(uint16_t pin, bool release) {
    /* Pull-up, speed and open-drain type are configured once in setup().
     * Only PB8/PB9 mode changes here; the IMU service owns these pins. */
    unsigned shift = pin == GPIO_PIN_8 ? 16U : 18U;
    uint32_t mode = GPIOB->MODER & ~(3U << shift);
    if (!release) {
        GPIOB->BSRR = (uint32_t)pin << 16U;
        mode |= 1U << shift;
    }
    GPIOB->MODER = mode;
}
#define SCL(v) wire_pin(GPIO_PIN_8, (v) != 0)
#define SDA(v) wire_pin(GPIO_PIN_9, (v) != 0)
#define READ_SCL() (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_8) == GPIO_PIN_SET)
#define READ_SDA() (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_9) == GPIO_PIN_SET)
static uint32_t micros(void) { return (uint16_t)TIM14->CNT; }
static void begin_byte(uint8_t value, bool receive) {
    bus_byte = value;
    bus_bit = 0;
    bus_receiving = receive;
    bus_phase = 3;
}
static bus_status_t start_bus(void *ctx, uint8_t address, uint8_t reg, uint8_t *data, size_t len,
                              bool write) {
    (void)ctx;
    bus_data = data;
    bus_addr = address;
    bus_reg = reg;
    bus_length = (unsigned)len;
    bus_bit = 0;
    bus_read = !write;
    bus_index = 0;
    bus_operation = 0;
    bus_result = BUS_OK;
    bus_state = BUS_BUSY;
    bus_phase = READ_SCL() && READ_SDA() ? 0U : 30U;
    edge_at = micros();
    return BUS_OK;
}
static bus_status_t poll_bus(void *ctx) {
    (void)ctx;
    uint32_t us = micros();
    if ((uint16_t)(us - edge_at) < 5U)
        return BUS_BUSY;
    edge_at = us;
    switch (bus_phase) {
    case 30:
        SDA(1);
        SCL(0);
        bus_phase = 31;
        break;
    case 31:
        SCL(1);
        bus_phase = 32;
        break;
    case 32:
        if (!READ_SCL())
            break;
        if (++bus_bit < 9)
            bus_phase = 30;
        else {
            SCL(0);
            SDA(0);
            bus_phase = 33;
        }
        break;
    case 33:
        SCL(1);
        bus_phase = 34;
        break;
    case 34:
        SDA(1);
        bus_phase = 35;
        break;
    case 35:
        if (READ_SCL() && READ_SDA())
            bus_phase = 0;
        break;
    case 0:
        SDA(0);
        bus_phase = 1;
        break; /* START */
    case 1:
        SCL(0);
        begin_byte((uint8_t)(bus_addr << 1), false);
        break;
    case 3:
        SDA(bus_receiving || (bus_byte & 0x80U));
        bus_phase = 4;
        break;
    case 4:
        SCL(1);
        bus_phase = 5;
        break;
    case 5:
        if (!READ_SCL())
            break; /* clock stretching */
        if (bus_receiving)
            bus_byte = (uint8_t)((bus_byte << 1) | READ_SDA());
        else
            bus_byte <<= 1;
        SCL(0);
        bus_phase = ++bus_bit == 8U ? 6U : 3U;
        break;
    case 6:
        SDA(!bus_receiving || bus_index + 1U == bus_length);
        bus_phase = 7;
        break;
    case 7:
        SCL(1);
        bus_phase = 8;
        break;
    case 8:
        if (!READ_SCL())
            break;
        if (!bus_receiving && READ_SDA())
            bus_result = BUS_NACK;
        SCL(0);
        bus_phase = 9;
        break;
    case 9:
        if (bus_result != BUS_OK) {
            bus_phase = 20;
            break;
        }
        if (bus_receiving) {
            bus_data[bus_index++] = bus_byte;
            if (bus_index == bus_length)
                bus_phase = 20;
            else
                begin_byte(0, true);
        } else if (bus_operation == 0) {
            bus_operation = 1;
            begin_byte(bus_reg, false);
        } else if (bus_operation == 1) {
            if (bus_read)
                bus_phase = 10;
            else {
                bus_operation = 3;
                begin_byte(bus_data[0], false);
            }
        } else if (bus_operation == 2)
            begin_byte(0, true);
        else
            bus_phase = 20;
        break;
    case 10:
        SDA(1);
        bus_phase = 11;
        break;
    case 11:
        SCL(1);
        bus_phase = 12;
        break;
    case 12:
        if (READ_SCL()) {
            SDA(0);
            bus_phase = 13;
        }
        break; /* repeated START */
    case 13:
        SCL(0);
        bus_operation = 2;
        begin_byte((uint8_t)((bus_addr << 1) | 1U), false);
        break;
    case 20:
        SDA(0);
        bus_phase = 21;
        break;
    case 21:
        SCL(1);
        bus_phase = 22;
        break;
    case 22:
        if (!READ_SCL())
            break;
        SDA(1);
        bus_state = bus_result;
        return bus_state; /* STOP */
    default:
        return BUS_ERROR;
    }
    return BUS_BUSY;
}
bool drawer_bus_edge_ready(void) {
    if ((uint16_t)(micros() - edge_at) < 5U)
        return false;
    /* Requeue immediately when a slave is holding the clock. */
    return (bus_phase != 5 && bus_phase != 8 && bus_phase != 22 && bus_phase != 32) || READ_SCL();
}
static void cancel_bus(void *ctx) {
    (void)ctx;
    SCL(1);
    SDA(1);
    bus_state = BUS_TIMEOUT;
}

sensor_bus_t drawer_bus(void) {
    HAL_I2C_DeInit(&hi2c1);
    GPIO_InitTypeDef gpio = {.Pin = GPIO_PIN_8 | GPIO_PIN_9,
                             .Mode = GPIO_MODE_OUTPUT_OD,
                             .Pull = GPIO_PULLUP,
                             .Speed = GPIO_SPEED_FREQ_LOW};
    HAL_GPIO_Init(GPIOB, &gpio);
    SCL(1);
    SDA(1);
    return (sensor_bus_t){0, start_bus, poll_bus, cancel_bus};
}
