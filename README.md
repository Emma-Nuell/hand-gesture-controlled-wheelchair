# Hand-Gesture-Controlled Wheelchair

A final-year mechatronics engineering project that uses a wireless glove to steer a scale-model wheelchair. Tilting the hand sends movement commands to an ESP32, which drives two rear wheels independently. The plywood chassis rests on two front swivel casters. This prototype was built for demonstration without a rider.

<p>
  <img src="images/1781750590888.jpg" alt="Side view of the plywood wheelchair prototype showing a rear drive wheel and a front caster" width="270">
  <img src="images/1781750590906.jpg" alt="Front view of the wheelchair prototype showing both front swivel casters" width="270">
</p>

## Final-year report

The report documents the chassis design, fabrication, and prototype tests. It describes ESP-NOW communication and pivot turns. The firmware in this repository uses a DX-BT24 Bluetooth module and turns in arcs. [Read the public copy of the final-year report (PDF)](docs/final-year-report.pdf)

## How it works

1. An Arduino Nano on the glove reads the MPU6050 accelerometer. The sketch smooths the tilt readings and uses the initial flat-hand position as its reference.
2. The glove sends gesture commands over Bluetooth. A DX-BT24 module passes the received data to the ESP32 over its second UART.
3. The ESP32 drives two JGA25-370 geared motors through a TB6612FNG dual motor driver. It varies the two rear wheel speeds to turn in an arc and commands a stop when serial input times out.

| Hand gesture | Movement |
| --- | --- |
| Fingers tilted down | Forward |
| Fingers tilted up | Reverse |
| Thumb tilted up | Turn left |
| Thumb tilted down | Turn right |
| Hand flat | Stop |

## Arduino sketches

Open each sketch in the Arduino IDE and select the board that matches your hardware.

| Sketch | Board | Dependencies |
| --- | --- | --- |
| [Glove controller](sketches/glove_code/glove_code.ino) | Arduino Nano | Arduino `Wire` library and the `I2Cdev` and `MPU6050` libraries from [I2Cdevlib](https://github.com/jrowberg/i2cdevlib/tree/master/Arduino) |
| [Wheelchair receiver](sketches/wheelchair_code/wheelchair_code.ino) | ESP32 Dev Module | Arduino core for ESP32 |

Both ends of the command link use 9600 baud. The glove sketch allows five seconds to establish its flat-hand reference at startup. Set `DEBUG_MODE` to `false` to suppress periodic diagnostic messages during Bluetooth use. Startup messages still appear on serial.

## Onboard electronics

<img src="images/1781750591040.jpg" alt="ESP32, breadboards, and motor wiring inside the plywood chassis" width="320">
