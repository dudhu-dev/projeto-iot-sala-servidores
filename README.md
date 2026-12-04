# Levantamento de Requisitos – Monitoramento IoT de Sala de Servidores

## 1. Problema
Salas de servidores e racks de TI operam 24/7 gerando calor contínuo. Falhas no sistema de ar-condicionado ou aumento repentino de umidade podem causar superaquecimento, desligamento inesperado de equipamentos e perda de dados. Este sistema resolve a falta de monitoramento em tempo real para uma **empresa de médio porte (cliente fictício: TechData Soluções)**, alertando a equipe técnica localmente e enviando telemetria para a nuvem AWS para histórico e auditoria.

## 2. Partes Interessadas
* **Técnicos de Infraestrutura / TI:** Utilizam o painel LCD local, o botão físico de silenciamento e acompanham os alertas em tempo real.
* **Gestor de TI:** Analisa o histórico de temperatura e umidade armazenado no banco de dados (DynamoDB) para manutenção preventiva do ar-condicionado.
* **Equipe de Desenvolvimento (Grupo SENAI):** Responsável pela montagem, programação, integração com API/AWS e manutenção do sistema.

## 3. Requisitos Funcionais (RF)
* **RF01:** O sistema deve ler continuamente a temperatura e a umidade relativa do ar interna da sala de servidores por meio de sensores conectados ao ESP32.
* **RF02:** O sistema deve consultar a API externa **Open-Meteo** via HTTP para obter a temperatura externa atual da cidade.
* **RF03:** O sistema deve exibir no display LCD a temperatura interna, a umidade, a temperatura externa da API e o status da conexão (Wi-Fi/AWS).
* **RF04:** O sistema deve acionar um LED verde quando estiver conectado corretamente à rede Wi-Fi e ao broker MQTT da AWS IoT Core.
* **RF05:** O sistema deve acionar um LED vermelho de alerta sempre que a temperatura interna ultrapassar o limite crítico configurado (ex.: > 27 °C).
* **RF06:** O sistema deve permitir que o usuário pressione um botão físico para silenciar/reconhecer o alerta visual/sonoro temporariamente ou alternar informações na tela.
* **RF07:** O sistema deve publicar periodicamente um payload JSON via protocolo MQTT no AWS IoT Core contendo: identificador do dispositivo, temperatura interna, umidade, temperatura externa (API), estado do alerta e timestamp.
* **RF08:** O sistema deve gravar os registros de telemetria recebidos no AWS IoT Core em uma tabela no Amazon DynamoDB por meio de uma Regra SQL.
* **RF09 (Extra - Alerta Inteligente):** O sistema deve cruzar a temperatura interna com a temperatura externa da API para identificar falha provável de climatização (sala quente com clima externo ameno).

## 4. Requisitos Não Funcionais (RNF)
* **RNF01 (Segurança):** Nenhuma chave privada (`.key`), certificado (`.pem`/`.crt`) ou credencial de Wi-Fi pode ser versionada no repositório GitHub, sendo bloqueada via `.gitignore`.
* **RNF02 (Desempenho):** A telemetria publicada pelo ESP32 deve chegar ao AWS IoT Core em menos de 2 segundos em condições normais de rede.
* **RNF03 (Disponibilidade e Resiliência):** Caso ocorra falha de leitura no sensor ou perda de conexão com a internet/API, o sistema não deve travar e deve exibir um aviso claro no display LCD.
* **RNF04 (Usabilidade):** As informações no display LCD devem ser organizadas de forma legível, sem textos cortados, permitindo leitura rápida a 1 metro de distância do rack.
* **RNF05 (Custo):** O sistema deve operar utilizando exclusivamente serviços gratuitos (API Open-Meteo sem chave) e recursos dentro da cota do AWS Academy Learner Lab.

## 5. Regras de Negócio (RN)
* **RN01:** O estado de alerta crítico é ativado automaticamente quando a temperatura interna for superior a $27\,^{\circ}\text{C}$ ou a umidade estiver fora da faixa segura (menor que 30% ou maior que 70%).
* **RN02:** Se a temperatura interna ultrapassar $27\,^{\circ}\text{C}$ **E** a temperatura externa (API Open-Meteo) estiver abaixo de $25\,^{\circ}\text{C}$, o sistema classifica o evento como *"Alerta Inteligente: Falha de Climatização"* (sugerindo ventilação ou verificação do ar-condicionado).
* **RN03:** Ao pressionar o botão de silenciar alerta, o estado de alerta local é reconhecido por 5 minutos, mas o flag de alerta continua sendo enviado na telemetria para a AWS enquanto a temperatura permanecer acima do limite.

## 6. Histórias de Usuário
* **HU01:** Como **técnico de TI**, quero **visualizar a temperatura interna, umidade e temperatura externa no LCD**, para **verificar rapidamente se a sala de servidores está dentro dos padrões ideais**.
  * *Critério de aceitação:* O LCD exibe os 3 valores atualizados e o status `AWS: OK` sem sobreposição de caracteres.
* **HU02:** Como **técnico de TI**, quero **ser alertado por um LED vermelho quando a sala esquentar demais e poder silenciar o aviso no botão**, para **agir rapidamente sem o incômodo contínuo durante a manutenção**.
  * *Critério de aceitação:* Ao elevar a temperatura do sensor acima de $27\,^{\circ}\text{C}$, o LED vermelho acende em até 2 segundos; ao apertar o botão, o alerta local é silenciado.
* **HU03:** Como **gestor de infraestrutura**, quero **que os dados dos sensores e da API sejam salvos automaticamente no DynamoDB**, para **consultar o histórico de incidentes térmicos da sala**.
  * *Critério de aceitação:* Cada mensagem publicada no tópico MQTT gera um novo item na tabela do DynamoDB contendo chaves `dispositivo` e `timestamp`.
* **HU04:** Como **operador do sistema**, quero **que o LCD me avise se o sensor desconectar ou o Wi-Fi cair**, para **não confiar em leituras congeladas ou desatualizadas**.
  * *Critério de aceitação:* Ao desconectar o fio de dados do sensor ou desligar o roteador, o LCD exibe mensagem de falha correspondente em até 5 segundos.

## 7. Diagrama da Arquitetura
```mermaid
flowchart LR
    Sensores[Sensores DHT + Botão] --> ESP32
    API[API Externa: Open-Meteo] <-->|HTTP GET JSON| ESP32
    ESP32 --> Atuadores[LEDs Status/Alerta + Display LCD]
    ESP32 -->|MQTT TLS| IoT[AWS IoT Core]
    IoT -->|Regra SQL| DDB[(Amazon DynamoDB)]
    IoT <-->|Estado Desejado/Reportado| Shadow[AWS Device Shadow]