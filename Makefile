T := $(OO_PS4_TOOLCHAIN)
B := $(T)/bin/linux
CID := IV0000-BBLD00001_00-BEATBLADE0000000
SFO := $(B)/PkgTool.Core sfo_setentry sce_sys/param.sfo

all:
	mkdir -p sce_module sce_sys/about
	cp $(T)/samples/input/sce_module/*.prx sce_module/
	cp $(T)/samples/input/sce_sys/about/right.sprx sce_sys/about/
	clang++ --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -isysroot $(T) -isystem $(T)/include/c++/v1 -isystem $(T)/include -c src/main.cpp -o main.o
	ld.lld -m elf_x86_64 -pie --script $(T)/link.x --eh-frame-hdr -L$(T)/lib main.o -o game.elf -lc -lkernel -lc++ -lSceVideoOut -lScePad -lSceUserService -lSceAudioOut -lSceSystemService $(T)/lib/crt1.o
	$(B)/create-fself -in=game.elf -out=game.oelf --eboot eboot.bin --paid 0x3800000000000011
	$(B)/PkgTool.Core sfo_new sce_sys/param.sfo
	$(SFO) APP_TYPE --type Integer --maxsize 4 --value 1
	$(SFO) APP_VER --type Utf8 --maxsize 8 --value '1.00'
	$(SFO) ATTRIBUTE --type Integer --maxsize 4 --value 0
	$(SFO) CATEGORY --type Utf8 --maxsize 4 --value 'gd'
	$(SFO) CONTENT_ID --type Utf8 --maxsize 48 --value '$(CID)'
	$(SFO) DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(SFO) SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(SFO) TITLE --type Utf8 --maxsize 128 --value 'Beat Blade'
	$(SFO) TITLE_ID --type Utf8 --maxsize 12 --value 'BBLD00001'
	$(SFO) VERSION --type Utf8 --maxsize 8 --value '1.00'
	$(B)/create-gp4 -out project.gp4 --content-id=$(CID) --files "eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png sce_sys/pic1.png $$(echo sce_module/*.prx) assets/track1.wav assets/beatmap.json"
	$(B)/PkgTool.Core pkg_build project.gp4 .
	mv $(CID).pkg BEAT_BLADE_PS4.pkg
