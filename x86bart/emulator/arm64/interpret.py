#!/usr/bin/env python3
import guest

app, record = guest.product("Run an app on the interpreter.", True)
raise SystemExit(app.play("interpret", *record).returncode)
