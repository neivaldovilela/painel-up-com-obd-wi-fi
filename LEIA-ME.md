# Painel do Up

Painel de velocidade, consumo, viagens e falhas. Funciona com um simulador ou, depois, com um adaptador OBD.

Para usar sem notebook, com uma placa ESP32 e o celular, veja `esp32/LEIA-ME.md`.

## Testar com o simulador

1. Instale o Python 3.9 ou mais novo (python.org). No Windows, marque "Add Python to PATH".
2. Extraia o zip e abra um terminal dentro da pasta `painel-up`.
3. Rode `py app.py` (no Mac ou Linux, `python3 app.py`).
4. O navegador abre em http://localhost:8000. Para sair, Ctrl+C.

Não precisa instalar mais nada. As viagens do histórico são inventadas, e uma falha de exemplo aparece cerca de 2 minutos depois de abrir. Para recomeçar, feche o programa e apague `simulador.db`.

## Usar no carro

1. Ainda com internet, rode `py -m pip install obd`.
2. Encaixe o adaptador, ligue o motor e conecte o notebook na rede Wi-Fi do adaptador (o aviso "Sem internet" é normal).
3. Rode `py app.py --carro` (no Mac ou Linux, `python3 app.py --carro`).
4. Se não conectar, confira o endereço em `porta_obd` no `config.json`. O padrão é `"socket://192.168.0.10:35000"`, o mais comum nos adaptadores Wi-Fi. Para adaptador USB ou Bluetooth, use a porta serial, por exemplo `"COM5"`.

Os dados vão para `carro.db`, separados do simulador. O programa só lê: não apaga falhas nem altera o carro. Deixe tudo iniciado antes de sair e não mexa no computador dirigindo.

**Bateria:** o programa tenta reconectar a cada 10 segundos com o carro desligado, o que pode impedir o adaptador de dormir. Feche o programa ou retire o adaptador ao estacionar.

## Abas

- **Agora:** velocímetro, rotação, consumo, turbo, temperaturas, tanque e viagem atual. A faixa clara de água e bateria é a normal; o traço branco por fora dos mostradores é o máximo da viagem.
- **Sensores:** tudo o que a central informa, com mínimo, máximo e gráfico. Cada carro oferece uma lista diferente.
- **Diagnóstico:** falhas confirmadas e pendentes, autotestes, chassi e o relatório da central. O relatório não inclui o chassi; a tela inclui, então cuidado ao mandar prints.
- **Viagens:** histórico, gráfico de qualquer sensor e arquivos CSV.

## Ajustar o consumo (`config.json`)

O consumo é estimado a partir do ar que entra no motor. Até calibrar, trate como aproximado.

- `combustivel`: `gasolina` ou `etanol`. Só é usado se a central não informar o teor de etanol.
- `tanque_litros`: capacidade do tanque, para a autonomia. Se não existir no arquivo, usa 50.
- `preco_litro`: o valor que vem é só um exemplo. Coloque o que você paga.
- `fator_calibracao`: encha o tanque, rode, encha de novo e divida os litros da bomba pelos litros do painel no mesmo período. Vale para as leituras novas; as antigas não são recalculadas.

Reinicie o programa depois de mudar.

## Arquivos

- `fontes.py`: simulador e leitura OBD
- `sensores.py`: nomes e unidades dos sensores
- `calculo.py`: contas de consumo e nota
- `coletor.py`: viagens e banco de dados
- `app.py`: programa principal
- `painel.html`: a tela
- `testes.py`: testes (`python testes.py`)
