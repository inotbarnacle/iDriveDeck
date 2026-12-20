package main

import (
	"archive/tar"
	"archive/zip"
	"bytes"
	"crypto/md5"
	"fmt"
	"image"
	"image/draw"
	"image/png"
	"io"
	"io/fs"
	"path"
	"regexp"
	"strconv"
	"strings"
)

const wideLayoutWidth = 1260
const previewHeight = 300

type layoutFit int

const (
	fitControls layoutFit = iota
	fitHorizontal
	fitPreview
)

var (
	rhmiBounds         = regexp.MustCompile(`(<property id=")(9|10|20|21)(" value=")(-?[0-9]+)(")`)
	previewState       = regexp.MustCompile(`(?s)<hmiState\b[^>]*\bid="64800"[^>]*>.*?</hmiState>`)
	sportRecordButtons = regexp.MustCompile(`(?s)<button\b[^>]*\baction="(?:160|161)"[^>]*(?:/>|>.*?</button>)`)
	sportSavedPage     = regexp.MustCompile(`(?s)(<hmiState\b[^>]*\bid="111"[^>]*>).*?(</hmiState>)`)
)

func (p panel) layoutWidth() int {
	return min(wideLayoutWidth, 540*p.width/p.height-180)
}

func fitSize(value, width int) int {
	if value < 0 {
		return -fitSize(-value, width)
	}
	return (value*width + wideLayoutWidth/2) / wideLayoutWidth
}

// Preview artwork uses its own pane, so it keeps its proportions on full-screen apps too.
func fitXML(raw []byte, width int, mode layoutFit) []byte {
	if width < wideLayoutWidth && bytes.Contains(raw, []byte(`text="SportDeck"`)) {
		raw = sportRecordButtons.ReplaceAll(raw, nil)
		raw = sportSavedPage.ReplaceAll(raw, []byte(`${1}<components><label id="4182" text="Recording and saved RPM curves require a wide display."><properties><property id="20" value="20"/><property id="21" value="100"/><property id="9" value="1200"/><property id="10" value="80"/></properties></label></components>${2}`))
	}
	return fitXMLAt(raw, width, mode, 0, 0)
}

func fitXMLAt(raw []byte, width int, mode layoutFit, offsetX, offsetY int) []byte {
	fit := func(data []byte, preview bool) []byte {
		if mode == fitPreview && !preview {
			return data
		}
		return rhmiBounds.ReplaceAllFunc(data, func(prop []byte) []byte {
			parts := rhmiBounds.FindSubmatch(prop)
			id := string(parts[2])
			if mode == fitHorizontal && !preview && (id == "10" || id == "21") {
				return prop
			}
			before, _ := strconv.Atoi(string(parts[4]))
			after := fitSize(before, width)
			if id == "9" || id == "10" {
				after = max(1, after)
			}
			if preview && id == "21" {
				after = before + (previewHeight-fitSize(previewHeight, width))/2
			} else if !preview && id == "20" {
				after += offsetX
			} else if !preview && id == "21" {
				after += offsetY
			}
			return fmt.Appendf(nil, "%s%s%s%d%s", parts[1], parts[2], parts[3], after, parts[5])
		})
	}
	var out bytes.Buffer
	end := 0
	for _, state := range previewState.FindAllIndex(raw, -1) {
		out.Write(fit(raw[end:state[0]], false))
		out.Write(fit(raw[state[0]:state[1]], true))
		end = state[1]
	}
	out.Write(fit(raw[end:], false))
	return out.Bytes()
}

func fitImages(raw []byte, width int, mode layoutFit) ([]byte, error) {
	source, err := zip.NewReader(bytes.NewReader(raw), int64(len(raw)))
	if err != nil {
		return nil, err
	}
	var buf bytes.Buffer
	archive := zip.NewWriter(&buf)
	for _, file := range source.File {
		if mode != fitControls && file.Name != "64802.png" {
			if err := archive.Copy(file); err != nil {
				return nil, err
			}
			continue
		}
		raw, err := fs.ReadFile(source, file.Name)
		if err != nil {
			return nil, err
		}
		bitmap, err := png.Decode(bytes.NewReader(raw))
		if err != nil {
			return nil, fmt.Errorf("%s: %w", file.Name, err)
		}
		size := bitmap.Bounds().Size()
		raster := resizeRGBA(bitmap, max(1, fitSize(size.X, width)), max(1, fitSize(size.Y, width)))
		writer, err := archive.Create(file.Name)
		if err != nil {
			return nil, err
		}
		if err := (&png.Encoder{CompressionLevel: png.BestSpeed}).Encode(writer, raster); err != nil {
			return nil, err
		}
	}
	if err := archive.Close(); err != nil {
		return nil, err
	}
	return buf.Bytes(), nil
}

// Interpolate premultiplied RGBA to preserve transparent edges on the instrument art.
func resizeRGBA(src image.Image, width, height int) *image.RGBA {
	size := src.Bounds().Size()
	input := image.NewRGBA(image.Rect(0, 0, size.X, size.Y))
	draw.Draw(input, input.Bounds(), src, src.Bounds().Min, draw.Src)
	output := image.NewRGBA(image.Rect(0, 0, width, height))
	for y := 0; y < height; y++ {
		posY := y * (size.Y - 1) * 256 / max(1, height-1)
		y0 := posY >> 8
		y1 := min(y0+1, size.Y-1)
		wy := posY & 255
		for x := 0; x < width; x++ {
			posX := x * (size.X - 1) * 256 / max(1, width-1)
			x0 := posX >> 8
			x1 := min(x0+1, size.X-1)
			wx := posX & 255
			for c := 0; c < 4; c++ {
				a := int(input.Pix[y0*input.Stride+x0*4+c])*(256-wx) + int(input.Pix[y0*input.Stride+x1*4+c])*wx
				b := int(input.Pix[y1*input.Stride+x0*4+c])*(256-wx) + int(input.Pix[y1*input.Stride+x1*4+c])*wx
				output.Pix[y*output.Stride+x*4+c] = byte((a*(256-wy) + b*wy + 32768) >> 16)
			}
		}
	}
	return output
}

// EntryNav2's native RHMI state has a measured 1250x470 viewport on a 1280x480 panel.
// Scale its artwork uniformly for other panel sizes, and centre the design in the
// available state. The margins on other panels still need vehicle validation.
func entryViewport(p panel) (width, offsetX, offsetY int) {
	const referenceWidth, referenceHeight = 1250, 470
	availableWidth, availableHeight := p.width-30, p.height-10
	width = min(availableWidth*wideLayoutWidth/referenceWidth, availableHeight*wideLayoutWidth/referenceHeight)
	offsetX = (availableWidth - fitSize(referenceWidth, width)) / 2
	offsetY = (availableHeight - fitSize(referenceHeight, width)) / 2
	return
}

func fitEntryArchive(raw []byte, p panel) ([]byte, error) {
	width, offsetX, offsetY := entryViewport(p)
	type member struct {
		header tar.Header
		data   []byte
	}
	var members []member
	checksum := -1
	sum := map[string][md5.Size]byte{}
	in := tar.NewReader(bytes.NewReader(raw))
	for {
		header, err := in.Next()
		if err == io.EOF {
			break
		}
		if err != nil {
			return nil, err
		}
		data, err := io.ReadAll(in)
		if err != nil {
			return nil, err
		}
		if strings.Contains(header.Name, "/Plugins/") {
			switch {
			case path.Ext(header.Name) == ".xml":
				data = fitXMLAt(data, width, fitControls, offsetX, offsetY)
			case strings.HasSuffix(header.Name, "_ALL_Images.zip"):
				data, err = fitImages(data, width, fitControls)
				if err != nil {
					return nil, err
				}
			}
			sum[header.Name] = md5.Sum(data)
		} else if path.Base(header.Name) == "MD5SUMS" {
			checksum = len(members)
		}
		members = append(members, member{*header, data})
	}
	if checksum < 0 {
		return nil, fmt.Errorf("missing EntryNav2 archive checksums")
	}
	root := path.Dir(members[checksum].header.Name)
	lines := strings.Split(string(members[checksum].data), "\n")
	for i, row := range lines {
		_, name, ok := strings.Cut(row, "  ")
		if digest, changed := sum[path.Join(root, name)]; ok && changed {
			lines[i] = fmt.Sprintf("%x  %s", digest, name)
		}
	}
	members[checksum].data = []byte(strings.Join(lines, "\n"))
	var buf bytes.Buffer
	out := tar.NewWriter(&buf)
	for _, item := range members {
		item.header.Size = int64(len(item.data))
		if err := out.WriteHeader(&item.header); err != nil {
			return nil, err
		}
		if _, err := out.Write(item.data); err != nil {
			return nil, err
		}
	}
	if err := out.Close(); err != nil {
		return nil, err
	}
	return buf.Bytes(), nil
}
