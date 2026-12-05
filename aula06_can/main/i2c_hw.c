#include "esp_rom_sys.h"
#include "i2c_hw.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/*****************************************************************************/

/******************************************************************************
* Definicoes 
******************************************************************************/
/*****************************************************************************/


/******************************************************************************
* Prototipos das funções
******************************************************************************/


/*****************************************************************************/

/******************************************************************************
 * Funcao:		i2c_delay(void) 
 * Entrada:		Nenhuma (void)
 * Saida:		Nenhuma (void)
 * Descricao:	Atraso para comunicacao.
 *****************************************************************************/
static inline void i2c_delay(void) 
{
    esp_rom_delay_us(5); 
}

/******************************************************************************
 * Funcao:		void SDA_OUTPUT(void) 
 * Entrada:		Nenhuma (void)
 * Saida:		Nenhuma (void)
 * Descricao:	Configura pino SDA -> saida e configura com dreno aberto.
 *****************************************************************************/
static inline void SDA_OUTPUT(void) 
{
    gpio_set_direction(SDA_PIN, GPIO_MODE_OUTPUT_OD);
}

/******************************************************************************
 * Funcao:		void SDA_INPUT(void) 
 * Entrada:		Nenhuma (void)
 * Saida:		Nenhuma (void)
 * Descricao:	Configura pino SDA <- entrada.
 *****************************************************************************/
static inline void SDA_INPUT(void) 
{
    gpio_set_direction(SDA_PIN, GPIO_MODE_INPUT);
}

/******************************************************************************
 * Funcao:		void SDA_LOW(void) 
 * Entrada:		Nenhuma (void)
 * Saida:		Nenhuma (void)
 * Descricao:	Configura pino SDA = 0.
 *****************************************************************************/
static inline void SDA_LOW(void) 
{
    SDA_OUTPUT();
    gpio_set_level(SDA_PIN, 0);
}

/******************************************************************************
 * Funcao:		void SDA_RELEASE(void) 
 * Entrada:		Nenhuma (void)
 * Saida:		Nenhuma (void)
 * Descricao:	Configura pino SDA = HIGH Z.
 *****************************************************************************/
static inline void SDA_RELEASE(void) 
{
    SDA_INPUT(); 
}

/******************************************************************************
 * Funcao:		void SCL_HIGH(void) 
 * Entrada:		Nenhuma (void)
 * Saida:		Nenhuma (void)
 * Descricao:	Configura pino SCL = 1.
 *****************************************************************************/
static inline void SCL_HIGH(void) 
{ 
    gpio_set_level(SCL_PIN, 1); 
}

/******************************************************************************
 * Funcao:		void SCL_LOW(void) 
 * Entrada:		Nenhuma (void)
 * Saida:		Nenhuma (void)
 * Descricao:	Configura pino SCL = 0.
 *****************************************************************************/
static inline void SCL_LOW(void)  
{ 
    gpio_set_level(SCL_PIN, 0); 
}

/******************************************************************************
 * Funcao:		void i2c_start(void) 
 * Entrada:		Nenhuma (void)
 * Saida:		Nenhuma (void)
 * Descricao:	Configura sequencia de start bit para barramento I2C.
 *****************************************************************************/
void i2c_start(void) 
{
    SDA_RELEASE();
    SCL_HIGH();
    i2c_delay();

    SDA_LOW();   // Start
    i2c_delay();

    SCL_LOW();
}

/******************************************************************************
 * Funcao:		void i2c_stop(void) 
 * Entrada:		Nenhuma (void)
 * Saida:		Nenhuma (void)
 * Descricao:	Configura sequencia de stop bit para barramento I2C.
 *****************************************************************************/
void i2c_stop(void) 
{
    SDA_LOW();
    i2c_delay();

    SCL_HIGH();
    i2c_delay();

    SDA_RELEASE(); // STOP
    i2c_delay();
}

/******************************************************************************
 * Funcao:		bool i2c_write_byte(uint8_t data) 
 * Entrada:		uint8_t data - dado a ser escrito no barramento I2C
 * Saida:		bool - 1:sucesso, 0:falha
 * Descricao:	Escreve um byte no barramento I2C.
 *****************************************************************************/
bool i2c_write_byte(uint8_t data) 
{
    for (int i = 0; i < 8; i++) 
    {
        if (data & 0x80) 
        {
            SDA_RELEASE();
        }
        else 
        {
            SDA_LOW();
        }

        i2c_delay();
        SCL_HIGH();
        i2c_delay();
        SCL_LOW();
        i2c_delay();

        data <<= 1;
    }

    // ACK
    SDA_RELEASE();

    i2c_delay();
    SCL_HIGH();
    i2c_delay();

    int ack = gpio_get_level(SDA_PIN);

    SCL_LOW();
    i2c_delay();

    return (ack == 0);
}

/******************************************************************************
 * Funcao:		uint8_t i2c_read_byte(bool ack) 
 * Entrada:		bool ack - valor para acknowledge
 * Saida:		uint8_t - valor lido no barramento I2C
 * Descricao:	Realiza a leitura de um byte no barramento I2C.
 *****************************************************************************/
uint8_t i2c_read_byte(bool ack) 
{
    uint8_t data = 0;

    SDA_RELEASE();

    for (int i = 0; i < 8; i++) 
    {
        SCL_HIGH();
        i2c_delay();

        data <<= 1;
        if (gpio_get_level(SDA_PIN)) data |= 1;

        SCL_LOW();
        i2c_delay();
    }

    // ACK / NACK
    if (ack) 
    {
        SDA_LOW();
    }
    else 
    {
        SDA_RELEASE();
    }

    i2c_delay();
    SCL_HIGH();
    i2c_delay();
    SCL_LOW();

    SDA_RELEASE();

    return data;
}

/******************************************************************************
 * Funcao:		void eeprom_wait_write(void)  
 * Entrada:		Nenhuma (void)
 * Saida:		Nenhuma (void)
 * Descricao:	Espera termino de escrito na memoria EEPROM.
 *****************************************************************************/
void eeprom_wait_write(void) 
{
    while (1) 
    {
        i2c_start();
        bool ack = i2c_write_byte(EEPROM_ADDR_WRITE);
        i2c_stop();

        if (ack) break;

        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

/******************************************************************************
 * Funcao:		void eeprom_write_byte(uint16_t addr, uint8_t data)  
 * Entrada:		uint16_t addr - endereço dentro da EEPROM
 *              uint8_t data - dado a ser escrito na EEPROM
 * Saida:		Nenhuma (void)
 * Descricao:	Escreve byte na EEPROM.
 *****************************************************************************/
void eeprom_write_byte(uint16_t addr, uint8_t data) 
{
    i2c_start();

    i2c_write_byte(EEPROM_ADDR_WRITE);
    i2c_write_byte(addr & 0xFF);
    i2c_write_byte(data);

    i2c_stop();

    eeprom_wait_write();
}

/******************************************************************************
 * Funcao:		uint8_t eeprom_read_byte(uint16_t addr)   
 * Entrada:		uint16_t addr - endereço dentro da EEPROM
 * Saida:		uint8_t - valor lido na EEPROM
 * Descricao:	Leitura de um byte na EEPROM.
 *****************************************************************************/
uint8_t eeprom_read_byte(uint16_t addr) 
{
    uint8_t data;

    i2c_start();
    i2c_write_byte(EEPROM_ADDR_WRITE);
    i2c_write_byte(addr & 0xFF);

    i2c_start();
    i2c_write_byte(EEPROM_ADDR_READ);

    data = i2c_read_byte(false);

    i2c_stop();

    return data;
}
