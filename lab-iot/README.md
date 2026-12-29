# Laboratorio IoT · ESP32 y Docker Compose

**Última actualización · 29 de diciembre de 2026**

Un ESP32 mide temperatura, humedad, posición de un potenciómetro y estado de cuatro interruptores. El laboratorio permite comparar tres formas de transportar las mismas mediciones. Un cuarto modo permite revisar sensores y red por USB.

**Estado comprobado en la placa y la notebook:** depuración e IP fija operativas. En MQTT se verificó el recorrido completo hasta MongoDB. La próxima prueba es HTTP GET.

## Selección al encender

Elegí las posiciones antes de encender o presionar RESET. El programa sigue leyendo los cuatro DIP como datos, pero solo el estado inicial de los dos primeros determina el modo. DIP 3 y 4 quedan libres como entradas.

| DIP 1 | DIP 2 | Modo | Qué sucede | Estado |
|---|---|---|---|---|
| OFF | OFF | MQTT | La placa publica cada 5 s y Python guarda las lecturas | Verificado |
| OFF | ON | HTTP GET | La placa atiende consultas en el puerto 80 | Firmware implementado, pendiente de prueba |
| ON | OFF | HTTP POST | La placa envía JSON cada 5 s si hay una URL configurada | Falta la API receptora y completar `POST_URL` |
| ON | ON | Depuración | Imprime sensores y red cada 5 s por Serial a 115200 baudios | Verificado |

Los modos son excluyentes. La conexión WiFi y los mensajes de diagnóstico de arranque son comunes. En depuración se muestran las entradas aunque falle WiFi.

## Hardware y cableado

Placa ESP32-WROOM-32, perfil Arduino **ESP32 Dev Module**. Usá masa común y señales de 3,3 V.

| Componente | GPIO | Conexión |
|---|---|---|
| DIP 1, 2, 3 y 4 | 36, 39, 34 y 35 respectivamente | Cada entrada lleva una resistencia externa de 10 kΩ a 3,3 V. El interruptor cerrado conecta a GND (ON) |
| Potenciómetro | 32 | Cursor al GPIO, extremos a 3,3 V y GND |
| DHT11 | 33 | DATA al GPIO, VCC a 3,3 V. Si el módulo no la incluye, usar resistencia de 4,7–10 kΩ entre DATA y 3,3 V |

El firmware lee los DIP y el ADC de 12 bits cada 100 ms. El porcentaje es la fracción de la escala 0–4095. Consulta el DHT11 cada 2,5 s. Si falla, envía temperatura y humedad como `null` y marca `dht_valid` como falso.

## Red y archivos de configuración

| Equipo o parámetro | Valor |
|---|---|
| SSID | LAB-ESP32 |
| Red y máscara | 192.168.10.0/24 · 255.255.255.0 |
| Notebook Ubuntu | 192.168.10.254 |
| ESP32 | 192.168.10.101 |
| Puerta de enlace y DNS del ESP32 | 192.168.10.1 |
| Broker MQTT | 192.168.10.254:1883 |

Evitá que el DHCP asigne las dos IP fijas a otros equipos. El ESP32 configura la IP antes de conectarse y vuelve a aplicarla si detecta una dirección o máscara distinta. Reintenta WiFi cada 15 s y MQTT cada 5 s.

- [Firmware esp2.ino](../esp2/esp2.ino) contiene pines, tiempos, modos, IP de la placa, tópicos y URL de POST. El ensayo inicial [esp1.ino](../esp1/esp1.ino) solo leía el DHT11 por Serial.
- `../esp2/variables.h` reúne `WIFI_SSID`, `WIFI_PASSWORD`, `MQTT_HOST`, `MQTT_USER` y `MQTT_PASSWORD`. Reemplazó a `mqtt_local.h`.
- `.env` contiene `LAB_IP`, `ESP_PASSWORD`, `READER_PASSWORD`, `MONGO_PASSWORD` y `ADMIN_PASSWORD`. Los dos archivos con credenciales son locales y están excluidos de Git. Guardá una copia privada y no publiques su contenido.
- [iniciar.sh](iniciar.sh) toma la IP y la clave MQTT de la placa desde `.env`, actualiza `variables.h` y conserva las credenciales WiFi. Si falta la cabecera, crea los campos WiFi vacíos. Completalos antes de compilar.

## Puesta en marcha

### Notebook

En Ubuntu 26.04, si faltan Docker, Compose v2 y Buildx, ejecutá una vez:

```bash
sudo apt update
sudo apt install docker.io docker-compose-v2 docker-buildx
sudo systemctl enable --now docker
sudo docker run --rm hello-world
```

Con la IP de la notebook ya configurada y el archivo local `.env` disponible, arrancá el proyecto. La primera descarga de imágenes y dependencias requiere Internet.

```bash
cd ~/IOTLAB/lab-iot
ip -br -4 addr
./iniciar.sh
sudo docker compose ps
```

[compose.yaml](compose.yaml) define tres servicios con reinicio `unless-stopped`. Mosquitto y MongoDB deben aparecer como `healthy` y el consumidor como `Up`. Para confirmar la escritura, consultá la colección.

### Placa

Usá el soporte ESP32 de Espressif y las bibliotecas DHT sensor library de Adafruit, Adafruit Unified Sensor y PubSubClient. Para regenerar solo la configuración sin arrancar Docker usá `./iniciar.sh --solo-config` desde el proyecto.

Cada cambio del firmware o de la cabecera requiere volver a cargar la placa. Cerrá el monitor serial antes de subir. Desde Ubuntu, ajustá el puerto si aparece otro en la lista.

```bash
arduino-cli board list
arduino-cli compile --upload --fqbn esp32:esp32:esp32 -p /dev/ttyUSB0 ~/IOTLAB/esp2
arduino-cli monitor -p /dev/ttyUSB0 --config baudrate=115200
```

Con ON/ON y RESET, comprobá que tanto la IP objetivo como la IP real sean `192.168.10.101`. Revisá SSID, máscara, gateway, DNS, MAC, canal, RSSI y sensores. Luego seleccioná OFF/OFF y reiniciá para publicar.

## MQTT y almacenamiento

```text
ESP32 → Mosquitto → consumidor Python → MongoDB (lab.telemetry)
```

| Servicio | Implementación y función |
|---|---|
| mosquitto | Eclipse Mosquitto 2. [Configuración](broker/mosquitto.conf), [permisos](broker/acl) y [arranque](broker/start.sh). El usuario esp32-01 publica y lector se suscribe |
| consumer | [Python 3.12](consumer/Dockerfile), Paho MQTT 2.1.0 y PyMongo 4.11.3. [main.py](consumer/main.py) exige JSON con dispositivo esp32-01 y ADC entero entre 0 y 4095 |
| mongo | MongoDB 8.0, red interna sin puerto publicado. [init.js](init.js) crea el usuario lector con permiso readWrite en lab y un índice descendente por received_at al inicializar un volumen vacío |

| Tópico | Contenido |
|---|---|
| `lab/esp32-01/telemetry` | JSON cada 5 s, QoS 0, sin retención |
| `lab/esp32-01/status` | Estado retenido `online` al conectar y última voluntad `offline` con QoS 1 ante desconexión inesperada. Keep Alive de 15 s |

El consumidor solo guarda telemetría. Añade la hora UTC de recepción en `received_at` y conserva el mensaje en `data`. MongoDB genera `_id`. Ejemplo real de la prueba, sin el identificador y con la fecha representada en ISO 8601:

```json
{
  "received_at": "2026-12-29T20:28:51.614Z",
  "data": {
    "device": "esp32-01",
    "dip": [false, false, false, false],
    "adc_raw": 3777,
    "adc_pct": 92.2,
    "temperature_c": 26,
    "humidity_pct": 15,
    "dht_valid": true,
    "wifi_connected": true,
    "ip": "192.168.10.101",
    "rssi_dbm": -24,
    "mqtt_enabled": true,
    "mqtt_connected": true,
    "uptime_ms": 95009
  }
}
```

### Verificación por etapas

Ejecutá los comandos desde `~/IOTLAB/lab-iot`. Para escuchar ambos tópicos usá una terminal y salí con Ctrl+C.

```bash
sudo docker compose exec mosquitto sh -c 'mosquitto_sub -u lector -P "$READER_PASSWORD" -v -t lab/esp32-01/status -t lab/esp32-01/telemetry'
```

Revisá los últimos registros del consumidor y las tres mediciones más recientes.

```bash
sudo docker compose logs --tail=10 consumer
sudo docker compose exec mongo mongosh --quiet --eval '
const lab = db.getSiblingDB("lab");
lab.auth("lector", process.env.MONGO_PASSWORD);
printjson(lab.telemetry.find().sort({received_at:-1}).limit(3).toArray());
'
```

### Operación y límites

- Para probar el broker solo, ejecutá `sudo docker compose stop consumer mongo`. Para reactivar los servicios, usá `sudo docker compose up -d`.
- Para apagar conservando los volúmenes `mqtt_data` y `mongo_data`, usá `sudo docker compose down`. La opción `-v` elimina los volúmenes. Cambiar las claves en `.env` no actualiza usuarios de una base ya inicializada.
- MQTT funciona sin TLS y el servidor HTTP del ESP32 no exige autenticación. Mantené ambos en la red aislada del laboratorio. Solo se publica el puerto 1883 de Compose en la IP de la notebook.
- La telemetría puede perderse durante cortes. El consumidor registra las lecturas descartadas y carece de una cola de reenvío.

## Próximas pruebas

1. **GET.** Seleccioná OFF/ON y reiniciá. Abrí el [panel del ESP32](http://192.168.10.101/) o ejecutá `curl http://192.168.10.101/api/data`. El panel consulta la API aproximadamente cada segundo. Falta verificar la respuesta y desarrollar el cliente de consulta en la notebook.
2. **POST.** Definir puerto y ruta de la API en la notebook, implementar el receptor y configurar `POST_URL` en el firmware. Actualmente está vacío. Tras cargarlo, probar ON/OFF y comprobar la respuesta HTTP y la escritura en MongoDB.
3. **Comparación.** Evaluar el campo `protocol` para distinguir el origen en MongoDB. El esquema actual aún no lo incluye.

## Historial de cambios y pruebas

| Fecha | Trabajo y resultado |
|---|---|
| 2026-12-28 | Se revisó la prueba del DHT11 y se amplió esp2 con selección al inicio, depuración y cliente POST. Se corrigió la clave WiFi y se verificó la depuración por Serial. |
| 2026-12-29 | Se creó el proyecto Compose con Mosquitto, Python y MongoDB. Se agrupó la configuración privada de la placa en variables.h. |
| 2026-12-29 | El monitor mostró inicialmente 192.168.10.252. Se añadieron gateway, DNS y verificación de IP. Tras cargar el firmware se confirmó 192.168.10.101/24. |
| 2026-12-29 | Se comprobó la publicación MQTT y la inserción en lab.telemetry a las 20:28:41.614, 20:28:46.614 y 20:28:51.614 UTC. Las tres lecturas estuvieron separadas por 5 s. |
| 2026-12-29 | Proyecto trasladado a `/home/gunny/IOTLAB`, incluidos esp1, esp2, lab-iot y AGENTS.md. Se conservaron el nombre de Compose y los volúmenes. Se dejó un enlace en `~/Arduino/lab-iot` para los montajes anteriores. |
 
Al modificar el proyecto, actualizá la sección afectada y registrá la fecha, el cambio, las pruebas realizadas y lo que quede pendiente.
