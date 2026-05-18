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

    def test_i2c_legacy_api_delegates_to_bsp_resource(self) -> None:
        source = read_text("components/bsp/src/i2c_bus.c")
        self.assertIn("bsp_i2c_bus_init()", source)
        self.assertIn("bsp_i2c_bus_get(&bus)", source)
        self.assertNotIn("i2c_new_master_bus", source)

    def test_audio_board_uses_bsp_bus_resources(self) -> None:
        source = read_text("components/bsp/src/audio/audio_board.c")
        for token in (
            "bsp_i2c_bus_init()",
            "bsp_i2c_bus_get(&bus->i2c_bus)",
            "bsp_i2s_bus_init()",
            "bsp_i2s_bus_get(&bus->i2s)",
            "bsp_i2s_bus_set_enabled(enabled)",
        ):
            self.assertIn(token, source)

    def test_app_core_uses_bsp_i2c_boundary(self) -> None:
        source = read_text("components/app_application/src/app_core.c")
        self.assertIn('#include "bsp_i2c.h"', source)
        self.assertIn("bsp_i2c_bus_init()", source)
        self.assertNotIn('#include "i2c_bus.h"', source)

    def test_display_and_button_pins_are_sourced_from_bsp(self) -> None:
        display_config = read_text("components/display/include/display_config.h")
        service_config = read_text("components/service/include/service_config.h")
        self.assertIn('#include "bsp_config.h"', display_config)
        self.assertIn("BSP_DISPLAY_MOSI_GPIO", display_config)
        self.assertIn('#include "bsp_config.h"', service_config)
        self.assertIn("BSP_BUTTON_KEY_GPIO", service_config)


if __name__ == "__main__":
    unittest.main()
