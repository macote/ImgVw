"""Check the configured desktop launchers against the application and package identities."""

import configparser
from pathlib import Path
import shlex
import sys
import unittest
import xml.etree.ElementTree as ET


APP_ID = "io.github.macote.ImgVw"
BUILD = Path(sys.argv.pop(1))
PACKAGING = Path(__file__).resolve().parents[3] / "packaging" / "linux"


def entry(suffix):
    data = configparser.ConfigParser(interpolation=None)
    data.optionxform = str
    with (BUILD / (APP_ID + suffix)).open(encoding="utf-8") as stream:
        data.read_file(stream)
    return data


class IntegrationTests(unittest.TestCase):
    def test_application(self):
        desktop = entry(".desktop")["Desktop Entry"]
        self.assertEqual(desktop["Type"], "Application")
        self.assertEqual(desktop["Icon"], APP_ID)
        self.assertEqual(desktop["StartupWMClass"], APP_ID)
        command, field = shlex.split(desktop["Exec"])
        self.assertTrue(command)
        self.assertNotIn("@IMGVW_DESKTOP_EXEC@", command)
        self.assertEqual(field, "%F")
        self.assertFalse(desktop.getboolean("Terminal"))
        self.assertEqual(set(desktop["MimeType"].rstrip(";").split(";")), {
            "image/jpeg", "image/png", "image/heif", "image/heic", "image/bmp",
            "image/gif", "image/tiff", "image/vnd.microsoft.icon", "image/x-icon",
        })

    def test_folder_action(self):
        service = entry(".servicemenu.desktop")
        desktop = service["Desktop Entry"]
        self.assertEqual(desktop["MimeType"], "inode/directory;")
        self.assertEqual(desktop["X-KDE-Protocols"], "file")
        action = service["Desktop Action " + desktop["Actions"].rstrip(";")]
        self.assertEqual(action["Icon"], APP_ID)
        command, field = shlex.split(action["Exec"])
        self.assertEqual(command, shlex.split(entry(".desktop")["Desktop Entry"]["Exec"])[0])
        self.assertEqual(field, "%f")

    def test_packaging(self):
        info = ET.parse(PACKAGING / (APP_ID + ".metainfo.xml"))
        self.assertEqual(info.findtext("id"), APP_ID)
        self.assertEqual(info.findtext("launchable[@type='desktop-id']"), APP_ID + ".desktop")
        manifest = (PACKAGING / "flatpak" / (APP_ID + ".yml")).read_text(encoding="utf-8")
        self.assertIn("app-id: " + APP_ID, manifest.splitlines())
        self.assertIn("-DIMGVW_INSTALL_KDE_SERVICEMENU=OFF", manifest)


if __name__ == "__main__":
    unittest.main()
