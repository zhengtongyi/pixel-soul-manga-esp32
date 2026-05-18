import pathlib
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]


def read_text(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


class BspResourceApiTests(unittest.TestCase):
    def test_resource_headers_exist(self) -> None:
        for path in (
            "components/bsp/include/bsp_board.h",
            "components/bsp/include/bsp_pins.h",
            "components/bsp/include/bsp_i2c.h",
            "components/bsp/include/bsp_i2s.h",
            "components/bsp/include/bsp_gpio.h",
        ):
            self.assertTrue((REPO_ROOT / path).is_file(), path)

    def test_legacy_bsp_public_bus_headers_are_removed(self) -> None:
        for path in (
            "components/bsp/include/i2c_bus.h",
            "components/bsp/src/i2c_bus.c",
            "components/bsp/include/audio_i2s.h",
        ):
            self.assertFalse((REPO_ROOT / path).exists(), path)

        bsp_cmake = read_text("components/bsp/CMakeLists.txt")
        self.assertNotIn("src/i2c_bus.c", bsp_cmake)
        self.assertIn("src/audio/audio_i2s.c", bsp_cmake)
        self.assertTrue((REPO_ROOT / "components/bsp/src/audio/audio_i2s.h").is_file())

    def test_bsp_does_not_create_audio_codec_devices(self) -> None:
        self.assertFalse((REPO_ROOT / "components/bsp/include/audio_board.h").exists())
        self.assertFalse((REPO_ROOT / "components/bsp/src/audio/audio_board.c").exists())

        bsp_cmake = read_text("components/bsp/CMakeLists.txt")
        self.assertNotIn("audio_board.c", bsp_cmake)
        self.assertNotIn("espressif__esp_codec_dev", bsp_cmake)

        for source_path in (REPO_ROOT / "components/bsp").rglob("*"):
            if source_path.suffix not in {".c", ".h"}:
                continue
            source = source_path.read_text(encoding="utf-8")
            self.assertNotIn("es7210_adc.h", source, str(source_path))
            self.assertNotIn("es8311_codec.h", source, str(source_path))

    def test_app_core_does_not_initialize_bsp_i2c_directly(self) -> None:
        source = read_text("components/app_application/src/app_core.c")
        self.assertNotIn('#include "bsp_i2c.h"', source)
        self.assertNotIn("bsp_i2c_bus_init()", source)
        self.assertNotIn('#include "i2c_bus.h"', source)

    def test_display_and_button_pins_are_sourced_from_bsp(self) -> None:
        display_config = read_text("components/display/include/display_config.h")
        service_config = read_text("components/service/include/service_config.h")
        self.assertIn('#include "bsp_config.h"', display_config)
        self.assertIn("BSP_DISPLAY_MOSI_GPIO", display_config)
        self.assertIn('#include "bsp_config.h"', service_config)
        self.assertIn("BSP_BUTTON_KEY_GPIO", service_config)

    def test_external_chip_drivers_are_service_private(self) -> None:
        for path in (
            "components/bsp/include/shtc3.h",
            "components/bsp/include/pcf85063.h",
            "components/bsp/include/audio_codec.h",
            "components/bsp/src/sensor/shtc3.c",
            "components/bsp/src/time/pcf85063.c",
            "components/bsp/src/audio/audio_codec.c",
        ):
            self.assertFalse((REPO_ROOT / path).exists(), path)

        for path in (
            "components/service/src/sensor/shtc3.h",
            "components/service/src/sensor/shtc3.c",
            "components/service/src/time/pcf85063.h",
            "components/service/src/time/pcf85063.c",
            "components/service/src/audio/audio_codec.h",
            "components/service/src/audio/audio_codec.c",
            "components/service/src/audio/audio_codec_board.h",
            "components/service/src/audio/audio_codec_board.c",
        ):
            self.assertTrue((REPO_ROOT / path).is_file(), path)

    def test_service_backends_use_bsp_resources_not_legacy_i2c_bus(self) -> None:
        for path in (
            "components/service/src/sensor/shtc3.c",
            "components/service/src/time/pcf85063.c",
        ):
            source = read_text(path)
            self.assertNotIn('#include "i2c_bus.h"', source, path)
            self.assertNotIn("i2c_bus_", source, path)

        for path in (
            "components/service/src/sensor/sensor_service.c",
            "components/service/src/time/time_service.c",
            "components/service/src/audio/audio_codec_board.h",
            "components/service/src/audio/audio_codec_board.c",
        ):
            source = read_text(path)
            self.assertNotIn('#include "i2c_bus.h"', source, path)
            self.assertNotIn('#include "audio_i2s.h"', source, path)

        self.assertIn("bsp_i2c_bus_get(&i2c_bus)", read_text("components/service/src/sensor/sensor_service.c"))
        self.assertIn("bsp_i2c_bus_get(&i2c_bus)", read_text("components/service/src/time/time_service.c"))


if __name__ == "__main__":
    unittest.main()
