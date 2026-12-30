package main

import (
	"errors"
	"fmt"
	"slices"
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
	Recovery                            bool
}

type outcome struct {
	State, Message, Head, Gateway, Local, Fingerprint string
}

func choose(names []string) ([]plugin, error) {
	return selectMenus(names, false)
}

func selectMenus(names []string, removal bool) ([]plugin, error) {
	available := append(append([]plugin(nil), apps...), fullscreenApps[0])
	if removal {
		available = append(available,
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
	return selected, nil
}

func perform(in request) outcome {
	if in.Recovery {
		return recoverHUD(in)
	}
	fail := func(err error) outcome { return outcome{Message: err.Error()} }
	if in.CheckOnly && in.Uninstall {
		return fail(errors.New("Choose one operation at a time."))
	}
	if slices.Contains(in.Apps, "CarPlayDeck") {
		in.CarPlay = true
		in.Apps = slices.DeleteFunc(in.Apps, func(name string) bool { return name == "CarPlayDeck" })
	}
	if in.CarPlay && !in.EntryNav && in.Projection == "" && len(in.Apps) == 0 {
		in.Projection = "carplay-hud"
		in.Fullscreen = false
	}
	if in.Platform == "" {
		if in.EntryNav {
			in.Platform = "entry"
		} else {
			in.Platform = "nbt"
		}
	}
	if in.CarPlay && in.Platform != "nbt" && in.Platform != "entry" {
		return fail(errors.New("CarPlayDeck requires NBT Evo."))
	}
	if in.EntryNav != (in.Platform == "entry") {
		return fail(errors.New("Choose a matching head unit and menu."))
	}
	if in.Projection != "" {
		if in.EntryNav || in.Fullscreen || len(in.Apps) != 0 {
			return fail(errors.New("Choose one projection option at a time."))
		}
		switch {
		case in.Platform == "nbt" && in.Projection == "carplay-hud":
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
		if in.Fullscreen || in.WiFi || strings.TrimSpace(in.Head) == "" || in.EntryPassword == "" ||
			(in.DisplayResolution != "" && !manualPanel(in.DisplayResolution).supported()) {
			return fail(errors.New("EntryNav2 needs wired ENET, the head-unit IP and its SSH password. Choose Automatic or a landscape display resolution."))
		}
		if len(in.Apps) != 0 || !in.CarPlay {
			entrySelection, err = selectEntryMenus(in.Apps)
			if err != nil {
				return fail(err)
			}
		}
	} else if in.Fullscreen {
		requested, selectErr := selectMenus(in.Apps, false)
		if selectErr != nil {
			return fail(selectErr)
		}
		if in.Uninstall {
			selection, err = fullScreenRemoval(requested)
		} else {
			selection, err = fullScreenSelection(requested)
		}
		if err != nil {
			return fail(err)
		}
	} else if in.Projection == "" {
		selection, err = selectMenus(in.Apps, in.Uninstall)
		if err != nil {
			return fail(err)
		}
		if !in.Uninstall {
			selection, err = fullScreenSelection(selection)
			if err != nil {
				return fail(err)
			}
			in.Fullscreen = true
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
		if !strings.HasPrefix(string(kernel), "Linux ") || !strings.Contains(string(kernel), "arm") {
			return fail(errors.New(wrongHeadUnit(kernel, true)))
		}
		var result outcome
		if len(entrySelection) != 0 {
			result, err = entryNav(runner, in, entrySelection, kernel)
			if err != nil {
				return fail(err)
			}
		}
		if in.CarPlay {
			message, err := entryCarPlay(runner, in.CheckOnly, in.Uninstall)
			if err != nil {
				return fail(fmt.Errorf("%s\n%w", result.Message, err))
			}
			if result.State == "" {
				result.State = "installed"
				if in.CheckOnly {
					result.State = "checked"
				}
				if in.Uninstall {
					result.State = "uninstalled"
				}
			}
			result.Message = strings.TrimSpace(result.Message + "\n" + message)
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
		message, err := performCarPlayAction(runner, in.CheckOnly, in.Uninstall, "")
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
		message := "None of the selected vehicle menus are installed."
		if count > 0 {
			message = fmt.Sprintf("Removed %d selected menus. Restart iDrive while parked. Backup on head unit: %s", count, backup)
		}
		if in.CarPlay {
			runner.commandTimeout = 90 * time.Second
			result, err := performCarPlayAction(runner, false, true, "")
			if err != nil {
				return fail(fmt.Errorf("%s\nCarPlayDeck: %w", message, err))
			}
			message += "\n" + result
		}
		return outcome{State: "uninstalled", Message: message}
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
		message := fmt.Sprintf("%s (%s). Gateway: %s. Selected connectors are available.\n%s", result.Version, result.Display, target.Gateway, result.Result)
		if in.CarPlay {
			runner.commandTimeout = 90 * time.Second
			plan, err := performCarPlayAction(runner, true, false, "")
			if err != nil {
				return fail(err)
			}
			message += "\n" + plan
		}
		return outcome{State: "checked", Message: message}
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
		visibleMenuCount(selection), result.Version, result.Display, backup)
	if !approvedFrameworkPair(result.pair) || (in.Fullscreen && result.pair != profiles["NBTevo_N18032I"]) {
		message += "\nVerify menu loading on this firmware while parked."
	}
	if result.gatewayUnavailable {
		message += "\nThe gateway did not answer. Apps that use ENET diagnostics need a reachable gateway."
	}
	if in.CarPlay {
		runner.commandTimeout = 90 * time.Second
		carplay, err := performCarPlayAction(runner, false, false, "")
		if err != nil {
			return fail(fmt.Errorf("%s\nCarPlayDeck installation failed: %w", message, err))
		}
		message += "\n" + carplay
	} else {
		managed, err := runner.run("if test -f "+carPlayLive+"/hud_only && grep -q 'CarPlayDeck' "+carPlayLive+"/CarPlayMenu.xml 2>/dev/null; then echo managed; fi", nil, 128)
		if err == nil && strings.TrimSpace(string(managed)) == "managed" {
			runner.commandTimeout = 90 * time.Second
			carplay, err := performCarPlayAction(runner, false, true, "")
			if err != nil {
				return fail(fmt.Errorf("%s\nUnable to remove the unselected CarPlayDeck: %w", message, err))
			}
			message += "\n" + carplay
		}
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
