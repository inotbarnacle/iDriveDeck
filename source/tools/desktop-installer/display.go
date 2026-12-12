package main

import (
	"fmt"
	"regexp"
	"strconv"
	"strings"
)

type panel struct{ width, height int }

var (
	layerSize   = regexp.MustCompile(`(?im)original size:\s*x\s*=\s*([0-9]{2,4}),\s*y\s*=\s*([0-9]{2,4})\b`)
	framebuffer = regexp.MustCompile(`(?m)(?:geometry\s+|(?:^|:))([0-9]{3,4})[ x]([0-9]{3,4})(?:\s|[pi-]|$)`)
	resolution  = regexp.MustCompile(`(?im)^[^\r\n]*resolution:\s*x\s*=\s*([0-9]{2,4}),\s*y\s*=\s*([0-9]{2,4})\b`)
	touchCoding = regexp.MustCompile(`(?im)^#Coded is:[^\r\n]*\btouch_screen\b`)
)

func readPanel(output []byte) panel {
	return parsePanel(resolution, output)
}

func parsePanel(pattern *regexp.Regexp, output []byte) panel {
	match := pattern.FindSubmatch(output)
	if match == nil {
		return panel{}
	}
	width, _ := strconv.Atoi(string(match[1]))
	height, _ := strconv.Atoi(string(match[2]))
	if width == 0 || height == 0 {
		return panel{}
	}
	return panel{width, height}
}

func (p panel) String() string {
	if p.width == 0 || p.height == 0 {
		return "Unknown"
	}
	return fmt.Sprintf("%d × %d", p.width, p.height)
}

// BMW RHMI uses a fixed logical height. Pick the widest bundled layout that fits the viewport.
func (p panel) layout() panel {
	if p.width*480 >= 1280*p.height {
		return panel{1280, 480}
	}
	if p.width*480 >= 960*p.height {
		return panel{960, 480}
	}
	return panel{800, 480}
}

func (p panel) compact() bool { return p.layout().width < 1280 }

func (p panel) supported() bool {
	return p.width >= 640 && p.width <= 4096 && p.height >= 360 && p.height <= 2160 &&
		p.width*3 >= p.height*5 && p.width <= p.height*4
}

func manualPanel(value string) panel {
	w, h, _ := strings.Cut(value, "x")
	width, widthErr := strconv.Atoi(w)
	height, heightErr := strconv.Atoi(h)
	if widthErr != nil || heightErr != nil {
		return panel{}
	}
	return panel{width, height}
}
