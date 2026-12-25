#!/usr/bin/env python3
import guest

app, record = guest.product("Run an app with its translations.", True)
raise SystemExit(app.play("run", "--modules", app.modules(), *record).returncode)
