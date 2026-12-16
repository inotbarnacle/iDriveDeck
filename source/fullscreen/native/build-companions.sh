# Called by native/build.sh from the full-screen project root.
build_companions() {
    standard=$1
    while read -r name original kind; do
        core=
        plugin_extra=native/out/n57.o
        worker_source=
        case "$original" in
            Bootmod3Suite) plugin_source=bootmod3_suite worker_source=bootmod3_suite_worker worker=bootmod3-qnx ;;
            MgFlasher) plugin_source=mg_flasher worker_source=mg_flasher_worker worker=mgflasher-qnx ;;
            XDriveControl) plugin_source=xdrive_control worker_source=xdrive_control_worker worker=xdrive-control-qnx ;;
            HybridDeck) plugin_source=hybrid_deck worker_source=hybrid_deck_worker worker=hybriddeck-collector-qnx ;;
            DeckAppearance) plugin_source=deck_appearance ;;
            SportDeck) plugin_source=sport_deck worker_source=sport_deck_worker worker=sportdeck-collector-qnx ;;
            DPFDeck)
                plugin_source=dpf_deck worker_source=dpf_deck_worker worker=dpfdeck-collector-qnx
                c -I"$standard/src/common" -O2 -fPIC -c "$standard/src/common/dpf_core.c" -o native/out/dpf-core.o
                core=native/out/dpf-core.o
                set -- "$standard/src/common/obd_capabilities.c" "$standard/src/common/dpf_regen_capabilities.c"
                ;;
            *) return 1 ;;
        esac
        if test "$original" != DPFDeck; then set --; fi
        mkdir -p "native/out/$name"
        qcc -V4.4.2,gcc_ntoarmv7le_gpp -lang-c++ -Wc,-std=gnu++98 -mno-unaligned-access -Wall -Wextra -Werror \
            -D_QNX_SOURCE -DID6_COMPANION "-DID6_MENU_NAME=\"$name\"" "-DID6_MENU_SURFACE=$kind" \
            -Inative/src -Inative/generated -Inative/sdk -I"$standard/src/common" -I"$standard/src/ipc" -I"$standard/src/plugins" -I"$standard/src/workers" \
            -O2 -fno-exceptions -fPIC -shared "$standard/src/plugins/$plugin_source.cpp" native/out/gauge_core.o $plugin_extra $core \
            "$NBTEVO_FRAMEWORKS_DIR/libAppFramework.A.so" "$NBTEVO_FRAMEWORKS_DIR/libCoreFramework.A.so" \
            -Lnative/out/link -lsocket -lm -Wl,--allow-shlib-undefined "-Wl,-soname,lib$name.so" \
            -o "native/out/$name/lib$name.so"
        if test -n "$worker_source"; then
            c -I"$standard/src/common" -I"$standard/src/ipc" -I"$standard/src/plugins" -I"$standard/src/workers" -O2 \
                "$standard/src/workers/$worker_source.c" native/out/gauge_core.o "$standard/src/common/diag_link.c" "$standard/src/common/n57.c" \
                "$standard"/src/common/most/*.c $core "$@" -Lnative/out/link -lm -lsocket -o "native/out/$name/$worker"
        fi
        cp "native/generated/$name.manifest" "native/generated/$name.xml" "native/out/$name/"
        if test "$original" = SportDeck; then
            cp "$standard/manifests/SportDeck_ALL_Images.zip" "native/out/$name/ID6FullSportDeck_ALL_Images.zip"
            c -I"$standard/src/common" -I"$standard/src/ipc" -I"$standard/src/workers" -O2 \
                "$standard/src/workers/boost_deck_worker.c" "$standard/src/workers/boost_tone.c" native/out/gauge_core.o \
                "$standard/src/common/diag_link.c" "$standard/src/common/n57.c" "$standard"/src/common/most/*.c \
                -Lnative/out/link -lm -lsocket -o "native/out/$name/boostdeck-collector-qnx"
        fi
    done < native/generated/companions.txt
}
