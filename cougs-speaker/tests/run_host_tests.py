#!/usr/bin/env python3
"""Run host regression tests with ASan/UBSan; no ESP-IDF installation required."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='cougs-tests-') as temporary:
    temporary = Path(temporary)
    headers = [
        'esp_err.h', 'esp_log.h', 'esp_check.h', 'esp_codec_dev.h',
        'esp_audio_simple_player.h', 'esp_timer.h', 'board_es8311.h',
        'board_io_expander.h', 'freertos/FreeRTOS.h', 'freertos/portmacro.h',
        'freertos/task.h', 'freertos/queue.h', 'esp_vfs_fat.h', 'sdmmc_cmd.h',
        'driver/sdmmc_host.h', 'driver/gpio.h',
    ]
    for name in headers:
        target = temporary / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text('#include "host_platform.h"\n')
    for name in ('test_audio_player', 'test_speech_decimator', 'test_sdcard'):
        binary = temporary / name
        subprocess.run([
            os.environ.get('CC', 'cc'), '-std=gnu11', '-g',
            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
            '-I', str(temporary), '-I', str(root / 'tests'),
            str(root / 'tests' / f'{name}.c'), '-o', str(binary),
        ], check=True)
        subprocess.run([str(binary)], check=True)
