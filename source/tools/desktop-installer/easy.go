package main

import (
	"errors"
	"fmt"
	"strings"
	"time"
)

type request struct {
	Apps                                []string
	EntryPassword, Projection, Platform string
	EntryNav, Fullscreen                bool
	Head, Gateway, Local, Fingerprint   string
	Version, DisplayResolution          string
	WiFi, CheckOnly, Uninstall, CarPlay bool
}

type outcome struct {
	State, Message, Head, Gateway, Local, Fingerprint string
}

func choose(names []string) ([]plugin, error) {
	return selectMenus(names, false)
}

func installableMenus() []plugin {
	var available []plugin
	for _, app := range apps {
		available = append(available, app)
	}
	return available
}

func selectMenus(names []string, removal bool) ([]plugin, error) {
	available := installableMenus()
	if removal {
		available = append(append([]plugin(nil), apps...),
			plugin{name: "ExhaustFlap", connector: "120"})
	}
	var selected []plugin
	seen := map[string]bool{}
	for _, name := range names {
		if seen[name] {
			return nil, errors.New("One menu was selected twice.")
		}
		seen[name] = true
		for _, app := range available {
			if app.name == name {
				selected = append(selected, app)
				break
			}
		}
	}
	if len(selected) == 0 || len(selected) != len(names) {
		return nil, errors.New("Choose at least one available menu.")
	}
	if !removal && ((seen["MhdMaps"] && seen["Bootmod3Suite"]) ||
		(seen["MgFlasher"] && (seen["MhdMaps"] || seen["Bootmod3Suite"]))) {
		return nil, errors.New("Choose the tuning suite that matches your car: MHD+, Bootmod3, or MG Flasher.")
	}
	return selected, nil
}

func perform(in request) outcome {
	fail := func(err error) outcome { return outcome{Message: err.Error()} }
	if in.CheckOnly && in.Uninstall {
		return fail(errors.New("Choose one operation at a time."))
	}
	if in.CarPlay && in.Projection == "" {
		in.Projection = "carplay-hud"
	}
	if in.Platform == "" {
		if in.EntryNav {
			in.Platform = "entry"
		} else {
			in.Platform = "nbt"
		}
	}
	if in.EntryNav != (in.Platform == "entry") {
		return fail(errors.New("Choose a matching head unit and menu."))
	}
	if in.Projection != "" {
		if in.EntryNav || in.Fullscreen || (in.Uninstall && in.Projection != "wired-carplay") || len(in.Apps) != 0 {
			return fail(errors.New("Choose one projection option at a time."))
		}
		switch {
		case in.Platform == "nbt" && (in.Projection == "carplay-hud" || in.Projection == "android-usb" || in.Projection == "wired-carplay"):
		default:
			return fail(errors.New("This projection option is unavailable for the selected head unit."))
		}
	} else if in.Platform != "nbt" && in.Platform != "entry" {
		return fail(errors.New("Select NBT Evo or EntryNav2."))
	}
	var selection []plugin
	var entrySelection []entryMenu
	var err error
	if in.EntryNav {
		if in.CarPlay || in.Fullscreen || in.WiFi || strings.TrimSpace(in.Head) == "" || in.EntryPassword == "" ||
			(in.DisplayResolution != "" && !manualPanel(in.DisplayResolution).supported()) {
			return fail(errors.New("EntryNav2 needs wired ENET, the head-unit IP and its SSH password. Choose Automatic or a landscape display resolution."))
		}
		entrySelection, err = selectEntryMenus(in.Apps)
		if err != nil {
			return fail(err)
		}
	} else if in.Fullscreen {
		if in.Uninstall && len(in.Apps) != 0 {
			return fail(errors.New("Choose one operation at a time."))
		}
		selection = fullscreenApps
		if in.Uninstall {
			selection = append(append([]plugin{}, fullscreenApps...), fullscreenCompanions...)
		}
		if len(in.Apps) != 0 {
			var companions []plugin
			companions, err = choose(in.Apps)
			if err != nil {
				return fail(err)
			}
			alternateTuning := false
			for _, app := range companions {
				switch app.name {
				case "Bootmod3Suite", "MgFlasher":
					alternateTuning = true
				case "XDriveControl", "HybridDeck", "DeckAppearance", "SportDeck", "DPFDeck":
				default:
					return fail(errors.New("That menu is already available in the full-screen bundle."))
				}
			}
			selection = nil
			for _, app := range fullscreenApps {
				if app.name != "ID6FullMhdMaps" || !alternateTuning {
					selection = append(selection, app)
				}
			}
			for _, app := range companions {
				replacement := app
				for _, full := range fullscreenCompanions {
					if full.name == "ID6Full"+app.name {
						replacement = full
						break
					}
				}
				selection = append(selection, replacement)
			}
		}
	} else if in.Projection == "" {
		selection, err = selectMenus(in.Apps, in.Uninstall)
		if err != nil {
			return fail(err)
		}
	}
	in.normalizeAddresses()
	if _, err := usableIP(in.Gateway); err != nil {
		return fail(err)
	}
	var target endpoint
	if in.Head == "" {
		target, err = findHead(in.WiFi, in.Gateway)
		if err != nil {
			return fail(err)
		}
	} else {
		if _, err := peerIP(in.Head); err != nil {
			return fail(err)
		}
		target = endpoint{Head: in.Head, Gateway: in.Gateway, Local: in.Local}
	}
	settings := vehicleInput{Head: target.Head, Gateway: target.Gateway, Local: target.Local,
		Fingerprint: in.Fingerprint, WiFi: in.WiFi, Version: strings.TrimSpace(in.Version),
		DisplayResolution: in.DisplayResolution, EntryNav: in.EntryNav, EntryPassword: in.EntryPassword}
	client, socket, observed, err := sshConnect(settings)
	if err != nil {
		if observed != "" && observed != in.Fingerprint {
			return outcome{State: "trust", Head: target.Head, Gateway: target.Gateway, Local: target.Local, Fingerprint: observed}
		}
		return fail(fmt.Errorf("SSH could not connect to %s. Check that temporary SSH access is enabled. %w", target.Head, err))
	}
	defer client.Close()
	runner := remote{client: client, socket: socket}
	kernel, err := runner.run("uname -a", nil, 1024)
	if err != nil {
		return fail(err)
	}
	if in.EntryNav {
		runner.commandTimeout = 90 * time.Second
		result, err := entryNav(runner, in, entrySelection, kernel)
		if err != nil {
			return fail(err)
		}
		return result
	}
	runner.split = strings.Contains(strings.ToLower(string(kernel)), "hu-jacinto")
	settings.Split = runner.split
	if in.Projection != "" {
		if !isNBTPlatform(kernel) {
			return fail(errors.New("This package requires an NBT Evo head unit running QNX 6.5 on ARM."))
		}
		runner.commandTimeout = 90 * time.Second
		var message string
		if in.Projection == "wired-carplay" {
			message, err = performWiredCarPlay(runner, settings, in.CheckOnly, in.Uninstall)
		} else if in.Projection == "carplay-hud" {
			message, err = performCarPlay(runner, in.CheckOnly)
		} else {
			message, err = performAndroidUSB(runner, in.CheckOnly)
		}
		if err != nil {
			return fail(err)
		}
		state := "installed"
		if in.Uninstall {
			state = "uninstalled"
		}
		if in.CheckOnly {
			state = "checked"
		}
		return outcome{State: state, Message: message}
	}
	if in.Uninstall {
		backup, count, err := uninstall(runner, selection)
		if err != nil {
			if backup != "" {
				return fail(fmt.Errorf("%w. Head-unit transaction folder %s", err, backup))
			}
			return fail(err)
		}
		if count == 0 {
			return outcome{State: "uninstalled", Message: "None of the selected menus are installed."}
		}
		return outcome{State: "uninstalled", Message: fmt.Sprintf(
			"Removed %d selected menus. Restart iDrive while parked. Backup on head unit: %s", count, backup)}
	}
	result := inspect(runner, settings, checkGateway)
	if !result.Ready {
		return fail(errors.New(result.Result))
	}
	if in.CheckOnly {
		replaced, err := replacedMenuBackups(runner, selection, true)
		if err != nil {
			return fail(err)
		}
		if err := checkConnectorsReplacing(runner, replaced, selection...); err != nil {
			return fail(err)
		}
		if in.Fullscreen && result.pair != profiles["NBTevo_N18032I"] {
			result.Result += " Full-screen rendering is pending validation on this firmware."
		}
		return outcome{State: "checked", Message: fmt.Sprintf("%s (%s). Gateway: %s. Selected connectors are available.\n%s", result.Version, result.Display, target.Gateway, result.Result)}
	}
	backup, err := installReplacing(runner, target.Gateway, result.screen, false, true, selection...)
	if err != nil {
		if backup != "" {
			return fail(fmt.Errorf("%w. Head-unit transaction folder %s", err, backup))
		}
		return fail(err)
	}
	message := fmt.Sprintf(
		"Installed and verified %d menus on %s (%s). Restart iDrive while parked. Backup on head unit: %s",
		len(selection), result.Version, result.Display, backup)
	if !approvedFrameworkPair(result.pair) || (in.Fullscreen && result.pair != profiles["NBTevo_N18032I"]) {
		message += "\nEarly beta: verify menu loading on this firmware while parked."
	}
	if result.gatewayUnavailable {
		message += "\nThe gateway did not answer. Apps that use ENET diagnostics need a reachable gateway."
	}
	return outcome{State: "installed", Message: message}
}

func (in *request) normalizeAddresses() {
	in.Head = strings.TrimSpace(in.Head)
	in.Gateway = strings.TrimSpace(in.Gateway)
	if in.Gateway == "" {
		in.Gateway = "169.254.21.3"
	}
}
