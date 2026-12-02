# TinyML Smart Parking System (ESP32-S3 + NanoNAS)

Master's research project developed at **FEEC / Unicamp** focused on **Hardware-Aware Neural Architecture Search (NanoNAS)** and **Edge AI** deployment on resource-constrained microcontrollers.

## Overview

Instead of streaming continuous video to the cloud, which requires high bandwidth, increases latency, and raises privacy concerns, this system performs **local image inference directly on an ESP32-S3** microcontroller and transmits only lightweight telemetry payloads via **MQTT**.

### End-to-End Pipeline

1. **Search:** Automatically find compact Convolutional Neural Network (CNN) architectures using **NanoNAS** (optimizing channel count $k$ and block depth $c$).
2. **Train & Evaluate:** Train and validate candidate models on the **PKLotPatches** dataset ($50 \times 50\text{ px}$ patches).
3. **Quantize:** Convert and quantize the best architecture to **8-bit integers (INT8)** using **TensorFlow Lite**.
4. **Deploy:** Run real-time local inference on the **ESP32-S3** using **ESP-IDF** and **TFLite Micro**.
5. **Monitor:** Send 54-byte JSON status packets via **MQTT** every 2 seconds to a backend stack (**Telegraf + InfluxDB + Grafana**).

## Key Benchmark Results (RGB vs. Grayscale)

Reducing the input representation from 3 channels (RGB) to 1 channel (Grayscale) significantly reduces computational cost and runtime memory while preserving classification accuracy on the ESP32-S3 (240 MHz):

| Metric | RGB Model (3 Channels) | Grayscale Model (1 Channel) | Variation |
| :--- | :---: | :---: | :---: |
| **Input Shape** | `[1, 50, 50, 3]` | `[1, 50, 50, 1]` | `-66.7%` |
| **Total Parameters** | `3,465` | `5,142` | `+48.4%` |
| **TFLite Model Size (Flash)** | `12.88 KB` | `16.38 KB` | `+27.2%` |
| **Operations (MACC)** | `572,536` | `439,563` | **`-23.2%`** |
| **Tensor Arena (SRAM)** | `17.37 KB` | `15.51 KB` | **`-10.7%`** |
| **Average Latency (240 MHz)** | `12.40 ms` | `10.43 ms` | **`-15.9%`** |
| **Test Accuracy (INT8)** | `99.23%` | `99.11%` | `-0.12%` |

### Runtime & Network Efficiency

* **Memory Stability:** Continuous execution without memory leaks, leaving over **7.89 MB of free PSRAM** for multi-spot expansion.
* **Ultra-Light Telemetry:** Fixed **54-byte JSON** messages published every **2 seconds** (`216 bps`), keeping local inference unaffected by network instability.

## Repository Structure

```text
smart_parking/
├── dashboard/
│   └── smart_parking_dashboard.json   # Grafana dashboard configuration
├── models/
│   ├── architecture_rgb.tflite        # Quantized INT8 RGB baseline model
│   └── model_grayscale.tflite         # Quantized INT8 Grayscale optimized model
├── nanonas_project/
│   └── NanoNAS/
│       ├── LICENSE                    # Original NanoNAS license
│       ├── NanoNAS.py                 # Core NAS search space and architecture builder
│       ├── search.py                  # Training, evaluation, and TFLite INT8 export script
│       └── stm32tflm/                 # Auxiliary deployment utilities
├── smart_parking/
│   ├── main/                          # ESP32-S3 C/C++ application source code (main.c)
│   ├── CMakeLists.txt                 # ESP-IDF build configuration
│   ├── partitions.csv                 # Flash memory partition table
│   └── sdkconfig.defaults             # Default ESP32-S3 hardware/PSRAM settings
└── smart_parking_bachend/
    ├── docker-compose.yml             # Backend services (MQTT / Telegraf / InfluxDB / Grafana)
    └── telegraf.conf                  # Telemetry ingestion configuration
```

## Hardware & Software Requirements

### Hardware Target

* **Microcontroller:** ESP32-S3 (240 MHz dual-core, with external PSRAM enabled)
* **Camera Module:** Compatible OV2640 / ESP32-S3 camera interface

### Software Stack

* **Python 3.9.15+** (TensorFlow 2.11.0+, NumPy, Scikit-learn, Pillow)
* **ESP-IDF** (v5.x recommended) with **ESP-TFLite-Micro**
* **Docker & Docker Compose** (for the telemetry backend and Grafana visualization)

## How to Run

### 1. Architecture Search & Model Generation (Python)

Create a virtual environment, install the required dependencies, and run the search script:

```bash
cd nanonas_project/NanoNAS
python3 -m venv ../nanonas_env
source ../nanonas_env/bin/activate
pip install tensorflow numpy scikit-learn pillow
python search.py
```

*The exported `.tflite` models are saved in the `models/` directory.*

### 2. Firmware Build & Flash (ESP32-S3)

Navigate to the firmware folder, set the target chip, build, and flash to the board:

```bash
cd smart_parking
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

*(You can also open the `smart_parking/` folder in VS Code using the official Espressif ESP-IDF extension.)*

### 3. Telemetry Backend & Dashboard (Docker)

Start the monitoring stack and import the dashboard into Grafana:

```bash
cd smart_parking_bachend
docker compose up -d
```

1. Open Grafana in your browser (default: `http://localhost:3000`).
2. Go to **Dashboards -> Import** and upload `dashboard/smart_parking_dashboard.json`.

## Limitations & Future Work

### Current Limitations

* Single parking spot monitoring per camera frame.
* Sensitivity to camera angle variations.

### Future Improvements

* Multi-spot detection using Multi-ROI processing backed by the available PSRAM.
* Mechanical camera stabilization.
* Sub-byte quantization (INT4) exploration.
* Feature offloading feasibility analysis.

## Author & Acknowledgments

* **Author:** Alex Mateus da Silva Ventura
* **Advisor:** Dr. Jonas Felipe Pereira de Queiroz
* **Institution:** School of Electrical and Computer Engineering (FEEC) — University of Campinas (UNICAMP)
* **Acknowledgments:** Special thanks to **Andrea Mattia Garavagno**, **Edoardo Ragusa**, **Antonio Frisoli**, and **Paolo Gastaldo** for developing and open-sourcing **NanoNAS**, which served as the foundation for the hardware-aware neural architecture search module in this project (see `nanonas_project/NanoNAS/LICENSE` for original license terms).

### Reference (NanoNAS)

If you use the NanoNAS module, please also cite the original work:

```bibtex
@article{garavagno2024affordable,
  title={An Affordable Hardware-aware Neural Architecture Search for Deploying Convolutional Neural Networks on Ultra-low-power Computing Platforms},
  author={Garavagno, Andrea Mattia and Ragusa, Edoardo and Frisoli, Antonio and Gastaldo, Paolo},
  journal={IEEE Sensors Letters},
  year={2024},
  publisher={IEEE}
}
```
