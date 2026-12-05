# Cluster CAN com ESP-IDF 6.1

Firmware para ESP32 que usa o banco `CANdb_Atividade01_Cluster_FELLYPE.dbc` como definição dos frames CAN. O ESP32 representa o nó `Cluster`: recebe dados do ECM e BCM, decodifica os sinais e transmite o estado do controle de cruzeiro para o ECM.

O arquivo DBC é carregado no CANoe como banco de dados da rede; ele define os IDs e sinais, mas não transmite por si só. No CANoe, configure os nós simulados para gerar as mensagens ECM e BCM. O ESP32 recebe esses frames e transmite `CruiseControl`; o CANoe decodifica esse frame usando o mesmo DBC. Deixe a interface CAN do CANoe ativa no barramento para confirmar os frames transmitidos pelo ESP32 com ACK.

## Mensagens implementadas

| ID CAN | Nome no DBC | Direção no Cluster | Sinais interpretados/transmitidos |
| --- | --- | --- | --- |
| `0x100` | ECM | Recepção | `Temp_Motor`, `Velocidade`, `Rotacao` |
| `0x200` | BCM | Recepção | `Farol`, `Freio`, `Porta`, `Seta_E_D`, `Iluminacao` |
| `0x300` | CruiseControl | Transmissão | `Velocidade_Cruise`, `Cruise_Ativo` |

O frame `0x300` é transmitido a cada 100 ms. Os dois sinais começam em zero, portanto o controle de cruzeiro inicia desligado. Os valores são codificados segundo posições e comprimentos de bit do DBC (little-endian Intel). O firmware monitora falhas de barramento e solicita recuperação automática após BUS-OFF.

O DBC não informa a velocidade do barramento; o projeto mantém 500 kbit/s, valor usado no exemplo anterior. Todos os nós e a interface CAN conectada precisam usar a mesma velocidade.

## Configuração do CANoe

Associe `CANdb_Atividade01_Cluster_FELLYPE.dbc` à rede e ao canal CAN usados pela interface Vector. No Simulation Setup, configure ECM para transmitir ID `0x100` e BCM para transmitir ID `0x200`; o DBC não define ciclos de transmissão, então escolha os ciclos desejados no CANoe. Coloque o CANoe Online e acompanhe no Trace o ID `0x300`, enviado pelo ESP32 a cada 100 ms. Os sinais devem aparecer decodificados como `Velocidade_Cruise` e `Cruise_Ativo`.

## Pinagem

O ESP32 não tem transceiver CAN integrado. Use um módulo transceiver CAN compatível com lógica de 3,3 V entre o ESP32 e o barramento:

| ESP32 | Transceiver CAN | Barramento |
| --- | --- | --- |
| GPIO21 (TWAI TX) | TXD | — |
| GPIO22 (TWAI RX) | RXD | — |
| 3V3 ou alimentação exigida pelo módulo | VCC | — |
| GND | GND | GND comum |
| — | CANH | CANH |
| — | CANL | CANL |

Confira a tensão lógica suportada pelo seu módulo. Conecte o ESP32 ao transceiver e o transceiver ao par CANH/CANL; não conecte CANH/CANL diretamente aos GPIOs. O barramento precisa de terminação de 120 Ω nas duas extremidades físicas.

GPIO21 e GPIO22 também aparecem como SDA e SCL no código antigo de I2C por software. Esse I2C não é inicializado neste firmware; não use esses mesmos pinos para I2C simultaneamente com TWAI.

## Compilar e gravar

Abra o terminal com o ambiente do ESP-IDF 6.1 ativado e execute na pasta do projeto:

```powershell
idf.py set-target esp32
idf.py build
idf.py -p COMx flash monitor
```

Substitua `COMx` pela porta serial da placa. O log serial mostra os sinais decodificados recebidos nos IDs `0x100` e `0x200`.
