package main

import (
	"archive/zip"
	"bytes"
	"crypto/sha256"
	"debug/elf"
	"encoding/json"
	"errors"
	"fmt"
	"regexp"
	"sort"
	"strconv"
	"strings"
)

type bundle struct {
	Name  string
	Data  []byte
	Files []string
}

type library struct {
	Name    string   `json:"name"`
	SHA256  string   `json:"sha256"`
	Size    int      `json:"size_bytes"`
	Exports []string `json:"dynamic_exports,omitempty"`
}

var frameworkNames = []string{"libAppFramework.A.so", "libCoreFramework.A.so"}
var hmiBuildPattern = regexp.MustCompile(`(?m)^(NBTevo_ID[45]_[A-Za-z0-9_.-]+ ID[45]_[A-Za-z0-9_.-]+ Build [0-9]+)[\r ]*$`)

// ID6 uses the ID5 folder. The original NBT has /opt/hmi/lib. Where an NBT Evo keeps ID4 isn't confirmed.
var hmiFolders = []string{"/opt/hmi/ID5", "/opt/hmi/ID4", "/opt/hmi"}

func libraryInfo(name string, raw []byte, machine elf.Machine) (library, error) {
	file, err := elf.NewFile(bytes.NewReader(raw))
	if err != nil {
		return library{}, fmt.Errorf("%s is not a readable ELF library", name)
	}
	defer file.Close()
	if file.Class != elf.ELFCLASS32 || file.Machine != machine || file.Data != elf.ELFDATA2LSB || file.Type != elf.ET_DYN {
		return library{}, fmt.Errorf("%s is not a 32-bit shared library for this head unit", name)
	}
	info := library{Name: name, SHA256: fmt.Sprintf("%x", sha256.Sum256(raw)), Size: len(raw)}
	symbols, err := file.DynamicSymbols()
	if err != nil && !errors.Is(err, elf.ErrNoSymbols) {
		return library{}, fmt.Errorf("could not read %s export table", name)
	}
	seen := map[string]bool{}
	for _, sym := range symbols {
		if sym.Name != "" && sym.Section != elf.SHN_UNDEF && !seen[sym.Name] {
			info.Exports = append(info.Exports, sym.Name)
			seen[sym.Name] = true
		}
	}
	sort.Strings(info.Exports)
	return info, nil
}

var displayPattern = regexp.MustCompile(`(?i)resolution:\s*x\s*=\s*([0-9]{2,4}),\s*y\s*=\s*([0-9]{2,4})\b`)

// listFolders names the HMI folders with shell builtins only. Some head units have no ls.
func listFolders(r remoteRunner, mounts []string) []string {
	output, err := r.run("for d in "+strings.Join(mounts, "/opt/hmi/* ")+`/opt/hmi/*; do if test -d "$d"; then echo "$d"; fi; done`, nil, 4096)
	if err != nil {
		return nil
	}
	return strings.Fields(string(output))
}

func collect(r remoteRunner, screenVersion string, includeLibraries bool) (bundle, error) {
	system, err := r.run("uname -a", nil, 512)
	fields := strings.Fields(string(system))
	unsuitable := errors.New("the SSH endpoint did not identify as a QNX head unit (NBT Evo or the original NBT)")
	if err != nil || len(fields) < 4 || fields[0] != "QNX" {
		return bundle{}, unsuitable
	}
	architecture, machine := "armle", elf.EM_ARM
	if cpu := fields[len(fields)-1]; strings.HasPrefix(cpu, "x86") {
		architecture, machine = "x86", elf.EM_386 // the original NBT
	} else if cpu != architecture {
		return bundle{}, unsuitable
	}
	node := "unknown"
	firmwarePath := "/opt/sys/etc/nbt_version.txt"
	mounts := []string{""}
	screenCommand := "/opt/sys/bin/LayerManagerControl get screen 0"
	if strings.Contains(fields[1], "jacinto") {
		node = "hu-jacinto"
		firmwarePath = "/etc/nbt_version.txt"
		mounts = []string{"/net/hu-omap/fs/sda0/repository/istep", "/net/hu-omap/fs/sda0"}
		screenCommand = "on -f hu-omap sh -c 'export LD_LIBRARY_PATH=/opt/sys/lib:/usr/lib:/lib; " + screenCommand + "'"
	} else if strings.Contains(fields[1], "omap") {
		node = "hu-omap"
	}
	rawVersion, _ := r.run("cat "+firmwarePath, nil, 1024)
	version := firmwareName(string(rawVersion))
	entered := firmwareName(screenVersion)
	if screenVersion != "" && entered == "" {
		return bundle{}, errors.New("enter the complete NBTevo or NBT code from the iDrive screen")
	}
	if entered != "" && version != "" && entered != version {
		return bundle{}, errors.New("the iDrive screen code and SSH firmware code differ")
	}
	if version == "" {
		version = entered
	}
	if version == "" {
		return bundle{}, errors.New("firmware code unavailable over SSH; enter the code shown in iDrive")
	}
	type display struct {
		Width  int `json:"width"`
		Height int `json:"height"`
	}
	report := struct {
		Schema       int       `json:"schema"`
		Firmware     string    `json:"firmware"`
		HMIBuild     string    `json:"hmi_build,omitempty"`
		SSHNode      string    `json:"ssh_node"`
		QNXRelease   string    `json:"qnx_release"`
		Architecture string    `json:"architecture"`
		HMIRoot      string    `json:"hmi_root,omitempty"`    // only when it isn't ID5
		HMIFolders   []string  `json:"hmi_folders,omitempty"` // likewise
		Display      *display  `json:"display,omitempty"`
		Libraries    []library `json:"framework_libraries"`
	}{Schema: 2, Firmware: version, SSHNode: node, QNXRelease: fields[2], Architecture: architecture}
	rawScreen, _ := r.run(screenCommand, nil, 32<<10)
	if size := displayPattern.FindSubmatch(rawScreen); len(size) == 3 {
		width, _ := strconv.Atoi(string(size[1]))
		height, _ := strconv.Atoi(string(size[2]))
		if width > 0 && height > 0 {
			report.Display = &display{width, height}
		}
	}

	files := make(map[string][]byte)
	var hmiRoots []string
	for _, folder := range hmiFolders {
		for _, mount := range mounts {
			hmiRoots = append(hmiRoots, mount+folder)
		}
	}
	for _, root := range hmiRoots {
		var libs []library
		rawLibs := make(map[string][]byte)
		for _, name := range frameworkNames {
			raw, err := r.run("cat "+root+"/lib/"+name, nil, 4<<20)
			if err != nil {
				break
			}
			info, err := libraryInfo(name, raw, machine)
			if err != nil {
				break
			}
			libs = append(libs, info)
			rawLibs[name] = raw
		}
		if len(libs) != len(frameworkNames) {
			continue
		}
		report.Libraries = libs
		if !strings.HasSuffix(root, "/ID5") {
			report.HMIRoot = root
			report.HMIFolders = listFolders(r, mounts)
		}
		hmi, _ := r.run("cat "+root+"/version.txt", nil, 1024)
		if build := hmiBuildPattern.FindSubmatch(hmi); len(build) > 1 {
			report.HMIBuild = string(build[1])
		}
		if includeLibraries {
			for name, raw := range rawLibs {
				files["frameworks/"+name] = raw
			}
		}
		break
	}
	if len(report.Libraries) == 0 {
		found := strings.Join(listFolders(r, mounts), ", ")
		if found == "" {
			found = "none reported"
		}
		return bundle{}, fmt.Errorf("could not read both framework libraries on %s. HMI folders: %s", node, found)
	}
	reportJSON, err := json.MarshalIndent(report, "", "  ")
	if err != nil {
		return bundle{}, err
	}
	files["compatibility.json"] = append(reportJSON, '\n')
	var result bundle
	result.Name = "Trio-compatibility-" + version + ".zip"
	for path := range files {
		result.Files = append(result.Files, path)
	}
	sort.Strings(result.Files)
	var output bytes.Buffer
	z := zip.NewWriter(&output)
	for _, path := range result.Files {
		w, err := z.Create(path)
		if err != nil {
			return bundle{}, err
		}
		if _, err = w.Write(files[path]); err != nil {
			return bundle{}, err
		}
	}
	if err = z.Close(); err != nil {
		return bundle{}, err
	}
	result.Data = output.Bytes()
	return result, nil
}
