"""Offline navigation under the virtual receiver."""
import time

from czlib import test, check, image_diff


@test("maps", "ui")
def ui_maps(ctx):
    """Observe movement, loss, reacquisition, pan, pin and help."""
    g = ctx.guest("ui-maps", sd=ctx.sd_image("ui"))
    g.start()
    try:
        g.boot(15)
        g.wait_quiet(1, 5)
        g.serial("app maps\n")
        check(g.wait(r"ui: app maps started", 5), "Maps did not start")

        def capture(name, *keys):
            for key in keys:
                g.key(key)
                time.sleep(0.18)
            time.sleep(0.3)
            path = ctx.artifact("maps-" + name + ".png")
            g.shot(path)
            return path

        start = capture("start")
        time.sleep(1.5)
        moved = capture("move", "SPACE")
        check(image_diff(start, moved) > .02, "no visible movement")
        lost = capture("lost", "g", "n", "n", "n")
        fixed = capture("fixed", "g")
        check(image_diff(lost, fixed) > .005, "no reacquisition")
        pin = capture("pin", "i", "RIGHT", "w")
        follow = capture("follow", "ENTER")
        check(image_diff(pin, follow) > .02, "did not recenter")
        capture("detail", "i")
        rotated = capture("heading", "u")
        back = capture("north", "u")
        check(image_diff(rotated, back) > .05, "course-up view unchanged")
        capture("help", "h")
        capture("overview", "ESC", "o", "o", "o")
        g.key("ESC")
        time.sleep(.5)
        check(not g.faulted(), f"fault: {g.faulted()}")
    finally:
        g.stop()
    return "simulated receiver, pan, zoom and pin"


@test("maps-tokyo", "ui")
def ui_tokyo(ctx):
    """Run only with a locally generated, disposable SD image."""
    import os
    from czlib import Skip
    image = os.environ.get("CZ_MAPS_TEST_IMAGE")
    if not image:
        raise Skip("optional local Tokyo map image")
    g = ctx.guest("ui-tokyo", sd=image)
    g.start()
    try:
        g.boot(15)
        g.wait_quiet(1, 5)
        out = g.cmd("mapvec neon snack", expect=r"mapvec results=[1-5]")
        check("NEON PASS" in out, "missing SIMD validation")
        kana = g.cmd("mapvec neon こーひーでひとやすみ", expect=r"mapvec results=[1-5]")
        check("terms=2" in kana and "NEON PASS" in kana, "kana query did not use both terms")
        g.cmd("mapvec neon zzzzunknown", expect="mapvec text only")
        g.cmd("mapvec qpu coffee", expect="QPU unavailable")
        bench = g.cmd("mapvec bench coffee", expect="QPU unavailable")
        check("NEON median_us=" in bench, "benchmark did not complete NEON")
        g.serial("app maps\n")
        check(g.wait(r"ui: app maps started", 5), "Maps did not start")
        time.sleep(1)
        def shot(name, *keys):
            for key in keys:
                g.key(key)
                time.sleep(.25)
            path = ctx.artifact("tokyo-" + name + ".png")
            g.shot(path)
            return path
        flat = shot("flat", "SPACE")
        if os.environ.get("CZ_MAPS_JAPAN"):
            shot("regions", "m")
            japan = shot("japan", "ENTER")
            kanto = shot("kanto", "k")
            north = shot("hokkaido", "b")
            check(image_diff(japan, kanto) > .1 and image_diff(kanto, north) > .1, "atlas switch failed")
            shot("sapporo", "s")
            shot("sapporo-cafe", "s", "c", "a", "f", "e", "ENTER")
            shot("sapporo-pin", "ENTER")
            shot("kanto-back", "k")
            shot("north-back", "b")
            back = shot("gps", "ENTER")
            check(image_diff(flat, back) < .05, "Tokyo position lost")
        towers = shot("towers", "3")
        check(image_diff(flat, towers) > .02, "PLATEAU layer missing")
        tilted = shot("heading", "u")
        check(image_diff(towers, tilted) > .05, "Tokyo rotation missing")
        shot("close", "u", "i")
        shot("walk", "3", "t", "SPACE")
        time.sleep(4)
        shot("park", "SPACE", "o")
        shot("pin", "LEFT", "w")
        direct = shot("direct", "d")
        route = shot("route", "d")
        check(image_diff(route, direct) > .005, "no route overlay")
        shot("query", "s", "c", "a", "f", "e")
        results = shot("places", "ENTER", "DOWN")
        target = shot("destination", "ENTER")
        check(image_diff(results, target) > .2, "place not selected")
        shot("return", "ENTER", "u")
        shot("modes", "v")
        shot("vector", "ESC", "s", "s", "n", "a", "c", "k", "ENTER")
        g.key("ENTER")
        time.sleep(.4)
        g.key("ESC")
        time.sleep(.5)
        check(not g.faulted(), f"fault: {g.faulted()}")
    finally:
        g.stop()
    return "local Tokyo map and PLATEAU overlay"
