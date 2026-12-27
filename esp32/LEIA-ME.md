# Painel do Up no ESP32

A placa conecta no adaptador OBD Wi-Fi e cria a rede "Painel do Up". O celular abre o painel nessa rede, sem internet e sem notebook.

**Placa:** ESP32-S3-DevKitC-1 N16R8 (16 MB de flash e 8 MB de PSRAM). Outras versões não servem para o arquivo pronto.

## Gravar a placa (Windows)

1. Instale o gravador, com internet: `py -m pip install esptool`
2. Ligue a placa no notebook com um cabo USB de dados.
3. Na pasta do arquivo: `py -m esptool --chip esp32s3 write-flash 0x0 painel-up-esp32.bin`
4. Se não conectar, segure o botão BOOT da placa, aperte e solte RST, solte BOOT e repita o comando.
5. Quando terminar, aperte RST.

Gravar uma versão nova não apaga os ajustes nem as viagens.

## Primeiro uso

1. No celular, entre no Wi-Fi "Painel do Up", senha `painel-up-2018`. Aceite ficar conectado sem internet.
2. Abra `http://10.0.0.1` no navegador.
3. Em Ajustes, troque a senha do painel. Para testar fora do carro, marque "Modo demonstração".
4. No carro, com o adaptador encaixado: Ajustes, Procurar redes, toque na rede do adaptador, desmarque a demonstração e salve.

Esqueceu a senha? Com a placa ligada, segure BOOT por 5 segundos: ela volta à senha inicial.

## Bom saber

- O programa só lê o carro. O comando de apagar falhas não existe no código.
- O adaptador costuma aceitar uma conexão por vez: feche o programa do notebook antes.
- A placa não tem relógio. Ela pega a hora do celular quando o painel é aberto e corrige as viagens feitas desde que foi ligada. Uma viagem em que o painel nunca foi aberto fica com data aproximada.
- Se a energia cair, perde-se no máximo os últimos 10 segundos.
- Cabem cerca de 100 horas de viagem. Depois, os gráficos das mais antigas são apagados e o resumo continua.
- Se a tomada 12 V não desliga com a chave, tire a placa e o adaptador ao estacionar para não gastar a bateria.

## Para mexer no código

- `painel_up/`: o programa. `obd.cpp` lê a central, `coletor.cpp` guarda as viagens, `api.cpp` responde à tela e `painel_up.ino` cuida do Wi-Fi.
- `gerar.py`: refaz `catalogo.h` e `pagina.h`. Rode depois de mudar `sensores.py` ou `painel.html`.
- `pc/`: roda o núcleo no computador, para testes.
- Arduino IDE, pacote esp32 da Espressif 3.3: placa "ESP32S3 Dev Module", Flash Size 16MB, Flash Mode DIO 80MHz, PSRAM OPI PSRAM, Partition Scheme "16M Flash (3MB APP/9.9MB FATFS)". O `partitions.csv` da pasta é usado no lugar do esquema.
