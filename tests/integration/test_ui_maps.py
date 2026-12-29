"""Offline navigation under the virtual receiver."""
import time

from czlib import test, check, image_diff, read_png


@test("maps", "ui")
def ui_maps(ctx):
    """Exercise the receiver, camera, prefecture zoom and named pins."""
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
        turned = capture("manual", "e", "e")
        check(image_diff(back, turned) > .05, "manual bearing unchanged")
        north = capture("reset", "q", "0")
        check(image_diff(north, back) < .02, "north reset moved the map")
        bare = capture("bare", "TAB")
        check(image_diff(north, bare) > .003, "HUD did not hide")
        restored = capture("hud", "TAB")
        check(image_diff(north, restored) < .02, "HUD did not return")
        half = capture("half", "i")
        quarter = capture("quarter", "i")
        check(image_diff(half, quarter) > .01, "quarter zoom unchanged")
        pan = capture("fine-pan", "RIGHT")
        check(image_diff(quarter, pan) > .01, "fine pan unchanged")
        capture("help", "h")
        overview = capture("overview", "ESC", "o", "o", "o", "o", "o")

        # The virtual town has no atlas SD files. Check the scale in the
        # OS title independently of the background and the system clock.
        def title(path):
            w, h, rows = read_png(path)
            return tuple(row[:3*w//2] for row in rows[:12*h//170])

        scales = [title(overview)]
        for mpp in (16, 32, 64, 128, 250, 500, 1000, 2000):
            scales.append(title(capture(f"wide-{mpp}", "o")))
        check(len(set(scales)) == len(scales), "wide zoom skipped or repeated a scale")
        check(title(capture("wide-limit", "o")) == scales[-1], "prefecture zoom exceeded limit")
        again = capture("detail-back", *(["i"] * 8))
        check(image_diff(overview, again) < .01, "zoom round trip changed camera or pin")

        # A single 2 km/px pan exceeds the demo pack. Keep the
        # same focus at 16 m/px until the user explicitly recentres.
        capture("far", *(["o"] * 8 + ["RIGHT"]))
        blocked = capture("outside", *(["i"] * 8))
        check(title(blocked) == scales[1], "zoom jumped outside the active pack")
        time.sleep(1.4)
        home = capture("home", "ENTER", "i")
        check(title(home) == scales[0], "could not return to local detail")

        ignored = capture("no-jumps", "j", "k")
        check(image_diff(home, ignored) < .01, "preview shortcut changed the map")
        results = capture("cafe-results", "s", "c", "a", "f", "e", "ENTER")
        named = capture("cafe-pin", "ENTER")
        check(image_diff(results, named) > .1, "search result was not opened")
        hidden = capture("cafe-bare", "TAB")
        shown = capture("cafe-restored", "TAB")
        cleared = capture("cafe-clear", "w")
        check(image_diff(named, shown) < .01, "HUD toggle lost the named pin")

        # Compare only the right-hand card, excluding the route, compass
        # and distance HUD. A pin marker alone must not satisfy the check.
        def card(path):
            w, h, rows = read_png(path)
            for row in rows[46*h//170:98*h//170]:
                for x in range(208*w//320, 316*w//320):
                    yield row[3*x:3*x+3]

        pixels = list(card(named))
        for other in (hidden, cleared):
            changed = sum(a != b for a, b in zip(pixels, card(other)))
            check(changed > len(pixels) * .5, "search details pane did not toggle")
        g.key("ESC")
        time.sleep(.5)
        check(not g.faulted(), f"fault: {g.faulted()}")
    finally:
        g.stop()
    return "simulated receiver, pan, prefecture zoom and named pin"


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
            # Restore north after a manual turn on maps that support rotation.
            shot(name + "-turn", "q")
            after = shot(name + "-restored", "0")
            check(image_diff(before, after) < .01, name + " changed after north reset")

        flat = shot("flat", "SPACE")
        if os.environ.get("CZ_MAPS_JAPAN"):
            shot("regions", "m")
            japan = shot("japan", "ENTER")
            kanto = shot("kanto", "m", "DOWN", "ENTER")
            north = shot("hokkaido", "m", "DOWN", "ENTER")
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
            shot("kanto-back", "m", *(["UP"] * 8), "ENTER")
            shot("north-back", "m", "DOWN", "ENTER")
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
        shot("save-name", "RIGHT", "b", "a", "p", "a", "r", "k")
        shot("saved-location", "ENTER")
        time.sleep(1.2)
        saved = shot("saved", "ESC", "b")
        restored = shot("restored", "ENTER")
        check(image_diff(saved, restored) > .05, "saved destination not restored")
        shot("remove", "b", "d")
        shot("removed", "ENTER")
        time.sleep(1.2)
        shot("modes", "ESC", "v")
        shot("vector", "ESC", "s", "s", "n", "a", "c", "k", "ENTER")
        g.key("ENTER")
        time.sleep(.4)
        g.key("ESC")
        time.sleep(.5)
        check(not g.faulted(), f"fault: {g.faulted()}")
    finally:
        g.stop()
    return "local Tokyo map and PLATEAU overlay"
