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
            "components/bsp/src/audio/audio_i2s.h",
            "components/bsp/src/audio/audio_i2s.c",
        ):
            self.assertFalse((REPO_ROOT / path).exists(), path)

        bsp_cmake = read_text("components/bsp/CMakeLists.txt")
        self.assertNotIn("src/i2c_bus.c", bsp_cmake)
        self.assertNotIn("src/audio/audio_i2s.c", bsp_cmake)

    def test_bsp_source_tree_has_no_capability_subdirectories(self) -> None:
        for path in (
            "components/bsp/src/audio",
            "components/bsp/src/sensor",
            "components/bsp/src/time",
        ):
            self.assertFalse((REPO_ROOT / path).exists(), path)

        bsp_source_names = {
            path.name for path in (REPO_ROOT / "components/bsp/src").glob("*.c")
        }
        self.assertEqual(
            {"bsp_board.c", "bsp_gpio.c", "bsp_i2c.c", "bsp_i2s.c"},
            bsp_source_names,
        )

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

    def test_board_init_owns_bus_initialization(self) -> None:
        board_header = read_text("components/bsp/include/bsp_board.h")
        board_source = read_text("components/bsp/src/bsp_board.c")
        main_source = read_text("main/app_main.c")
        main_cmake = read_text("main/CMakeLists.txt")

        self.assertIn("bsp_board_bus_init_t", board_header)
        self.assertIn("bsp_board_init_config_t", board_header)
        self.assertIn("bsp_board_init_config_defaults", board_header)
        self.assertIn("bsp_board_init", board_header)
        self.assertIn("bsp_i2c_bus_init()", board_source)
        self.assertIn("bsp_i2s_bus_init()", board_source)
        self.assertIn("bsp_board_init(NULL)", main_source)
        self.assertIn("bsp", main_cmake)

    def test_i2s_bus_uses_std_tx_and_tdm4_rx_for_aec(self) -> None:
        source = read_text("components/bsp/src/bsp_i2s.c")

        self.assertIn("i2s_channel_init_std_mode(s_bus.tx_handle", source)
        self.assertIn("i2s_channel_init_tdm_mode(s_bus.rx_handle", source)
        for token in ("I2S_TDM_SLOT0", "I2S_TDM_SLOT1", "I2S_TDM_SLOT2", "I2S_TDM_SLOT3"):
            self.assertIn(token, source)
        self.assertIn("tdm_cfg.slot_cfg.total_slot = 4", source)
        self.assertIn("tx=STD rx=TDM4", source)

    def test_service_does_not_initialize_bsp_buses(self) -> None:
        for path in (REPO_ROOT / "components/service").rglob("*"):
            if path.suffix not in {".c", ".h"}:
                continue
            source = path.read_text(encoding="utf-8")
            self.assertNotIn("bsp_i2c_bus_init()", source, str(path))
            self.assertNotIn("bsp_i2s_bus_init()", source, str(path))

    def test_sensor_service_smoke_is_i2c_only_and_before_default_board_init(self) -> None:
        root_cmake = read_text("CMakeLists.txt")
        app_main = read_text("main/app_main.c")
        smoke = read_text("components/test/src/test_sensor_service.c")

        self.assertIn("TEST_SENSOR_SERVICE_SMOKE_ENABLED", root_cmake)
        self.assertLess(
            app_main.index("#if TEST_SENSOR_SERVICE_SMOKE_ENABLED"),
            app_main.index("bsp_board_init(NULL)"),
        )
        self.assertIn("board_config.buses.i2c = true", smoke)
        self.assertIn("board_config.buses.i2s = false", smoke)
        self.assertNotIn("app_application_start", smoke)
        self.assertNotIn("audio_service_init", smoke)
        self.assertNotIn("time_service_init", smoke)
        self.assertNotIn("net_service_init", smoke)

    def test_display_and_button_pins_are_sourced_from_bsp(self) -> None:
        display_config = read_text("components/display/include/display_config.h")
        service_config = read_text("components/service/include/service_config.h")
        self.assertIn('#include "bsp_config.h"', display_config)
        self.assertIn("BSP_DISPLAY_MOSI_GPIO", display_config)
        self.assertIn('#include "bsp_config.h"', service_config)
        self.assertIn("BSP_BUTTON_KEY_GPIO", service_config)

    def test_external_chip_config_is_owned_by_service(self) -> None:
        board_header = read_text("components/bsp/include/bsp_board.h")
        bsp_config = read_text("components/bsp/include/bsp_config.h")
        service_config = read_text("components/service/include/service_config.h")

        for token in (
            "es8311_addr",
            "es7210_addr",
            "shtc3_addr",
            "pcf85063_addr",
            "shtc3_temp_offset_c",
            "time_valid_min_year",
        ):
            self.assertNotIn(token, board_header)

        for token in (
            "BSP_AUDIO_ES8311_ADDR",
            "BSP_AUDIO_ES7210_ADDR",
            "BSP_SHTC3_I2C_ADDR",
            "BSP_SHTC3_TEMP_OFFSET_C",
            "BSP_PCF85063_I2C_ADDR",
            "BSP_TIME_VALID_MIN_YEAR",
        ):
            self.assertNotIn(token, bsp_config)
            self.assertNotIn(token, service_config)

        for token in (
            "SERVICE_AUDIO_ES8311_ADDR",
            "SERVICE_AUDIO_ES7210_ADDR",
            "SERVICE_SENSOR_SHTC3_I2C_ADDR",
            "SERVICE_SENSOR_SHTC3_TEMP_OFFSET_C",
            "SERVICE_TIME_PCF85063_I2C_ADDR",
            "SERVICE_TIME_VALID_MIN_YEAR",
        ):
            self.assertIn(token, service_config)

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
        self.assertIn("bsp_i2s_bus_get(&bus->i2s)", read_text("components/service/src/audio/audio_codec_board.c"))

        self.assertIn("SERVICE_SENSOR_SHTC3_I2C_ADDR", read_text("components/service/src/sensor/sensor_service.c"))
        self.assertIn("SERVICE_TIME_PCF85063_I2C_ADDR", read_text("components/service/src/time/time_service.c"))
        self.assertIn("SERVICE_AUDIO_ES8311_ADDR", read_text("components/service/src/audio/audio_codec_board.c"))
        self.assertIn("SERVICE_AUDIO_ES7210_ADDR", read_text("components/service/src/audio/audio_codec_board.c"))


if __name__ == "__main__":
    unittest.main()
