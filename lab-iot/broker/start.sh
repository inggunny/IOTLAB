set -eu
umask 077
file=/tmp/mqtt.passwd
mosquitto_passwd -b -c "$file" esp32-01 "$ESP_PASSWORD"
mosquitto_passwd -b "$file" lector "$READER_PASSWORD"
chown mosquitto:mosquitto "$file" /mosquitto/data
unset ESP_PASSWORD READER_PASSWORD
exec mosquitto -c /lab/mosquitto.conf
