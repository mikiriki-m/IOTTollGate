IoT Smart Toll Gate System

An IoT-based automated toll gate system consisting of an ESP32 hardware node and a backend HTTP server with database integration.
Hardware Architecture
Components

    Microcontroller: ESP32

    Display: LCD Screen

    Proximity Detection: HC-SR04 Ultrasonic Distance Sensor

    Identification: RFID Module

    Audio Feedback: Buzzer

    Actuator: Step motor

Diagram

<img width="1490" height="762" alt="image" src="https://github.com/user-attachments/assets/0b168b54-0230-4594-9f08-f76eee4e7dec" />

Wiring & Circuit Notes

    Voltage Divider Note: A voltage divider is placed on the ultrasonic sensor's Echo pin to step down its 5V output signal to a safe 3.3V level for the ESP32 GPIO pin.

System Logic & Workflow
1. Entry Gate Mode

    Vehicle Detection: The ultrasonic sensor detects an approaching vehicle within 40 cm.

    Authentication: The system scans the user's RFID tag/card.

    Server Logging: The gate sends a request to the HTTP server recording which entry gate the user entered through.

    Gate Action: A welcome message appears on the LCD, the buzzer sounds, and the gate opens for 10 seconds.

2. Exit (Toll) Gate Mode

    Vehicle Detection: The ultrasonic sensor detects the vehicle arriving at the exit gate within 40 cm.

    Authentication & Billing: The RFID tag is scanned and sent to the HTTP server. The server calculates the toll based on its route pricing table and updates the user's account balance.

    Gate Action:

        Sufficient Funds: The transaction succeeds and the gate opens.

        Insufficient Funds: The LCD displays an insufficient balance message, the buzzer triggers an alert, and the gate remains closed.

Software & Backend
Current Implementation

    HTTP Server: Handles incoming requests and gate validation from ESP32 nodes.

    Databases: Stores user accounts/balances, device control states, and system telemetry.

Planned Features (Admin Panel)

An administrative web panel is planned to configure and monitor devices with the following capabilities:

    Operating Mode Switching: Toggle each device between Entry Gate and Exit Gate modes.

    Route Pricing Management: Configure and update toll prices between different entry and exit points.

    Telemetry & Visualization: Collect device telemetry data and display it via graphical charts.
