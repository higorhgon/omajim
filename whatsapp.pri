# Links the static Rust WhatsApp FFI library (whatsapp/ -> libomajim_wa.a).
# Set OMAJIM_WA_LIB_DIR to override where libomajim_wa.a lives (used for
# cross-compilation targets such as Android, macOS, and Windows).

!no_whatsapp {
    DEFINES += OMAJIM_HAS_WHATSAPP
    INCLUDEPATH += $$PWD/whatsapp/include

    WA_LIB_DIR = $$(OMAJIM_WA_LIB_DIR)
    isEmpty(WA_LIB_DIR) {
        WA_LIB_DIR = $$PWD/whatsapp/target/release
    }

    LIBS += -L$$WA_LIB_DIR -lomajim_wa
    PRE_TARGETDEPS += $$WA_LIB_DIR/libomajim_wa.a

    linux:!android {
        LIBS += -lasound -lpthread -ldl -lm
    }
    macx {
        LIBS += -framework Security -framework CoreFoundation -framework SystemConfiguration -framework AudioUnit -framework CoreAudio
    }
    win32 {
        LIBS += -lws2_32 -luserenv -lbcrypt -lntdll -lcrypt32 -lsecur32 -ladvapi32 -ldsound -lole32
    }
    android {
        LIBS += -laaudio -landroid -llog -ldl -lm
    }
}
