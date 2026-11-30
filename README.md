# PHYTOR---SMART-PLANT-MONITORING-SYSTEM-
A low-cost plant monitor built with an ESP32 and an ESP32-CAM. It measures air temperature and humidity, leaf temperature, soil moisture, and light level. It waters the plant automatically when the soil is dry, or on command from a web dashboard, and it takes a leaf photo on request.

## Features
- Live readings: air temperature, humidity, leaf temperature, soil moisture (%), and light level (%)
- Automatic watering with hysteresis: the pump starts below lower limit set soil moisture and stops above upper limit set
- Manual Start and Manual Stop buttons on the web dashboard
- 60-second safety limit on each pump run
- Leaf photo from the ESP32-CAM, shown on the dashboard

## Hardware
- ESP32 DevKit V1 (controller and web server)
- ESP32-CAM AI Thinker (leaf camera)
- DHT22 (air temperature and humidity)
- MLX90614 (leaf temperature, I2C)
- Analog soil moisture sensor
- LDR light sensor module
- Relay module and DC water pump
- 7.4 V Li-ion battery with LM2596 buck converter (5 V for the electronics)
- 1N4007 diodes (ESP32 supply and pump flyback protection)
- FTDI USB-serial adapter for programming

## Pin Map (ESP32 DevKit)

| Function | Pin |
|---|---|
| DHT22 data | D4 |
| MLX90614 SCL / SDA | D25 / D26 |
| Soil moisture (analog) | D34 |
| LDR light (analog) | D35 |
| Relay input | D5 |

## Setup
1. Install the Arduino IDE with the ESP32 board package.
2. Install these libraries: **DHT sensor library** (Adafruit), **Adafruit MLX90614 Library**, and **Adafruit Unified Sensor**.
3. Open both sketches and enter your Wi-Fi name and password.
4. Upload the ESP32-CAM sketch first. Open the Serial Monitor at 115200 baud and note the IP address it prints.
5. Put that IP in `camIP` in the main ESP32 sketch, then upload it.
6. Open the main ESP32's IP address in a browser to view the dashboard.

## Calibration
- **Soil sensor:** Record the raw reading in dry air and in water, then set `SOIL_DRY` and `SOIL_WET` in the main sketch.
- **Light sensor:** Check the reading in dark and bright light. If it reads backwards, swap `0` and `100` in the light mapping.
- **Relay logic:** If the pump runs when it should be off, swap `RELAY_ON` and `RELAY_OFF`.

## Repository Layout
- `esp32_phytor.ino`: main controller sketch
- `esp32_cam_phytor.ino`: camera sketch
- `Phytor.3mf`,`water tank demo vesion.3mf`: enclosure models
- `phytor-dashboard`: web page

## Safety
The pump runs from the battery supply through the relay. The ESP32 pins only switch the relay and never drive the motor directly. Keep water away from the electronics.

## Circuit
See `circuit diagram.jpeg` for the full circuit.
