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
        for layer in (["tokyo", "plateau", "sapporo"] if os.environ.get("CZ_MAPS_JAPAN") else ["tokyo", "plateau"]):
            result = g.cmd("mapgeom " + layer, expect="mapgeom QPU unavailable")
            check("mapgeom NEON PASS" in result, "projection failed for " + layer)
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
        def check_projection(name, before):
            # Q is informational. Compare the same map once its toast expires.
            shot(name + "-info", "q")
            time.sleep(1.7)
            after = shot(name + "-restored")
            check(image_diff(before, after) < .01, name + " changed after projection help")

        flat = shot("flat", "SPACE")
        if os.environ.get("CZ_MAPS_JAPAN"):
            shot("regions", "m")
            japan = shot("japan", "ENTER")
            kanto = shot("kanto", "k")
            north = shot("hokkaido", "b")
            check(image_diff(japan, kanto) > .1 and image_diff(kanto, north) > .1, "atlas switch failed")
            local = shot("sapporo", "s")
            check_projection("sapporo", local)
            shot("sapporo-cafe", "s", "c", "a", "f", "e", "ENTER")
            preview = shot("sapporo-pin", "ENTER")
            cleared = shot("sapporo-clear", "w")
            check(image_diff(preview, cleared) > .003, "Sapporo pin did not clear")
            shot("sapporo-start", "LEFT", "a")
            planned = shot("sapporo-plan", "RIGHT", "RIGHT", "DOWN", "d")
            check(image_diff(cleared, planned) > .02, "no Sapporo route preview")
            shot("sapporo-steps", "l")
            shot("sapporo-bend", "DOWN", "ENTER")
            shot("kanto-back", "k")
            shot("north-back", "b")
            back = shot("gps", "ENTER")
            check(image_diff(flat, back) < .05, "Tokyo position lost")
        shot("roads-render", "4")
        time.sleep(1.2)
        shot("nearby", "s", "ENTER")
        roads = shot("nearby-back", "ESC", "ESC")
        check_projection("roads", roads)
        towers = shot("towers", "3")
        check(image_diff(roads, towers) > .02, "PLATEAU layer missing")
        check_projection("towers", towers)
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
        shot("steps", "l")
        shot("query", "ESC", "s", "c", "a", "f", "e")
        results = shot("places", "ENTER", "DOWN")
        target = shot("destination", "ENTER")
        check(image_diff(results, target) > .2, "place not selected")
        shot("return", "ENTER", "u")
        sim = shot("plan-sim", "p")
        time.sleep(1)
        moved = shot("plan-move", "SPACE")
        check(image_diff(sim, moved) > .01, "walk simulation did not advance")
        shot("plan-end", "SPACE")
        time.sleep(1)
        shot("arrival")
        shot("restart", "r", "SPACE")
        shot("save-name", "RIGHT", "y", "ENTER", "p", "a", "r", "k")
        shot("saved-location", "ENTER")
        time.sleep(1.2)
        saved = shot("saved", "ENTER", "y", "DOWN")
        restored = shot("restored", "ENTER", "ENTER")
        check(image_diff(saved, restored) > .05, "saved destination not restored")
        shot("remove", "y", "DOWN", "ENTER", "DOWN", "ENTER")
        shot("removed", "ENTER")
        time.sleep(1.2)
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
