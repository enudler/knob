# Passes KNOB_OTA_PASSWORD from src/secrets.h to the Wi-Fi uploader.
import re
from pathlib import Path

Import("env")  # noqa: F821

secrets = Path(env.subst("$PROJECT_SRC_DIR")) / "secrets.h"  # noqa: F821
text = secrets.read_text() if secrets.exists() else ""
match = re.search(r'^#define KNOB_OTA_PASSWORD "([^"]+)"', text, re.M)
if match:
    env.Append(UPLOADERFLAGS=["--auth=" + match.group(1)])  # noqa: F821
