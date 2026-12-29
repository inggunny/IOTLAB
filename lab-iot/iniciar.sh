#!/bin/sh
set -eu
cd "$(dirname "$0")"
. ./.env
umask 077
header=../esp2/variables.h
if [ ! -f "$header" ]; then
  printf '%s\n' '#pragma once' 'const char* WIFI_SSID = "";' 'const char* WIFI_PASSWORD = "";' > "$header"
  echo "Completá los datos WiFi en $header"
fi
tmp=$(mktemp "$header.XXXXXX")
trap 'rm -f "$tmp"' EXIT
sed '/^const char\* MQTT_\(HOST\|USER\|PASSWORD\) =/d' "$header" > "$tmp"
printf 'const char* MQTT_HOST = "%s";\nconst char* MQTT_USER = "esp32-01";\nconst char* MQTT_PASSWORD = "%s";\n' "$LAB_IP" "$ESP_PASSWORD" >> "$tmp"
mv "$tmp" "$header"
if [ "${1:-}" = "--solo-config" ]; then exit 0; fi
if docker info >/dev/null 2>&1; then
  docker compose up -d --build --wait
else
  sudo docker compose up -d --build --wait
fi
