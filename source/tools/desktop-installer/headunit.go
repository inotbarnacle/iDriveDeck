package main

import (
	"fmt"
	"path"
	"strings"
)

// One car model can have several head units. A MINI F56 came with the older EntryNav, the original NBT, an NBT Evo
// that still runs ID4, or one that iDriveDeck supports. These messages say which one answered over SSH.

// wrongHeadUnit explains the uname of a head unit that isn't the chosen type.
func wrongHeadUnit(kernel []byte, entryNav bool) string {
	if fields := strings.Fields(string(kernel)); len(fields) > 1 {
		switch system, cpu := fields[0], fields[len(fields)-1]; {
		case system == "QNX" && strings.HasPrefix(cpu, "x86"):
			return "This is an original NBT head unit. iDriveDeck needs an NBT Evo with ID5 or ID6, or an EntryNav2."
		case system == "QNX" && entryNav:
			return "This head unit isn't an EntryNav2. Choose NBT Evo as the head unit."
		case system == "Linux" && !entryNav:
			return "This head unit isn't an NBT Evo. Choose EntryNav2 as the head unit."
		}
	}
	if entryNav {
		return "EntryNav2 requires an ARM Linux head unit."
	}
	return "The head unit must report QNX 6.5.0 ARM."
}

// listInterfaces names the folders in /opt/hmi with shell builtins only. Some head units have no ls.
const listInterfaces = `for d in /opt/hmi/*; do if test -d "$d"; then echo "$d"; fi; done`

// missingInterface explains an NBT Evo without the ID5 folder, which ID6 uses too. It returns "" if the folder is
// there or the head unit didn't say.
func missingInterface(r remoteRunner, version string) string {
	output, err := r.run(listInterfaces, nil, 2048)
	if err != nil {
		return ""
	}
	var found []string
	for _, folder := range strings.Fields(string(output)) {
		name := path.Base(folder)
		if name == "ID5" {
			return ""
		}
		found = append(found, name)
	}
	if len(found) == 0 {
		return ""
	}
	return fmt.Sprintf("This head unit has no ID5 or ID6 interface. If it still runs ID4, it needs an update to ID5 or ID6 first. Firmware: %s. Found in /opt/hmi: %s.",
		version, strings.Join(found, ", "))
}
