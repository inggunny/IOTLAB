import json
import logging
import os
from datetime import datetime, timezone

TOPIC = "lab/esp32-01/telemetry"


def document(payload):
    data = json.loads(payload)
    if not isinstance(data, dict) or data.get("device") != "esp32-01":
        raise ValueError("Dispositivo inesperado")
    if type(data.get("adc_raw")) is not int or not 0 <= data["adc_raw"] <= 4095:
        raise ValueError("ADC inválido")
    return {"received_at": datetime.now(timezone.utc), "data": data}


def main():
    import paho.mqtt.client as mqtt
    from pymongo import MongoClient
    from pymongo.errors import PyMongoError

    logging.basicConfig(level=logging.INFO)
    mongo = MongoClient("mongo", username="lector", password=os.environ["MONGO_PASSWORD"],
                        authSource="lab", serverSelectionTimeoutMS=5000)
    mongo.admin.command("ping")
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="lab-consumer")
    client.username_pw_set("lector", os.environ["READER_PASSWORD"])

    def connected(client, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            logging.error("Conexión rechazada: %s", reason_code)
            return
        client.subscribe(TOPIC)
        logging.info("Conectado a MQTT, solicitando %s", TOPIC)

    def receive(client, userdata, message):
        try:
            record = document(message.payload)
            result = mongo.lab.telemetry.insert_one(record)
            logging.info("Lectura guardada: %s", result.inserted_id)
        except (ValueError, OverflowError, PyMongoError) as error:
            logging.error("Lectura descartada: %s", error)

    client.on_connect = connected
    client.on_message = receive
    client.connect_async("mosquitto", 1883)
    client.loop_forever(retry_first_connection=True)


if __name__ == "__main__":
    main()
