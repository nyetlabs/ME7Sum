# FOR MSVSS nmake only

OUT = build\msvc
TARGET = $(OUT)\me7sum.exe
DLL = $(OUT)\me7sum.dll
PKG = build\me7sum-$(GIT_VERSION)-win.zip
SOURCES = crc32.c me7sum.c image.c str.c range.c rsa.c md5.c \
	os/pgetopt.c \
	csum/common.c csum/reg.c csum/vag-me74.c csum/page-ends.c csum/vag-csum.c csum/me72-me78.c csum/m38.c \
	family/me72.c family/me74.c family/me78.c family/vag-family.c
LIBRARIES = Ws2_32.lib mpir/mpir-2017.lib

CFLAGS = /O2 /I. -D__GIT_VERSION=\"$(GIT_VERSION)\"

PLUGIN = plugin/slots.c plugin/tunerpro.c

all: $(TARGET) $(DLL)

$(TARGET): $(SOURCES)
	if not exist $(OUT) mkdir $(OUT)
	cl /nologo /EHsc /Fo$(OUT)\ /Fe$(TARGET) /Fd$(OUT)\ $(CFLAGS) /Tc $(SOURCES) $(LIBRARIES)

$(DLL): $(SOURCES) $(PLUGIN) plugin/me7sum.def
	if not exist $(OUT) mkdir $(OUT)
	cl /nologo /EHsc /LD /Fo$(OUT)\ /Fe$(DLL) /Fd$(OUT)\ $(CFLAGS) /Tc $(SOURCES) $(PLUGIN) $(LIBRARIES) /link /DEF:plugin\me7sum.def /IMPLIB:$(OUT)\me7sum.lib
	dumpbin /nologo /exports $(DLL) > $(OUT)\me7sum.exports
	findstr /C:"MMCSCalculateChecksum" $(OUT)\me7sum.exports
	findstr /C:"MMCSGetChecksumInfo" $(OUT)\me7sum.exports
	findstr /C:"MMCSGetChecksumPluginInfo" $(OUT)\me7sum.exports
	findstr /C:"MMCSGetLastErrorMessage" $(OUT)\me7sum.exports
	findstr /C:"MMMH" $(OUT)\me7sum.exports
	del $(OUT)\me7sum.exports

# Flat zip: tar -C stores each group at the archive root.
package: $(TARGET) $(DLL)
	if exist $(PKG) del /q $(PKG)
	tar -a -cf $(PKG) -C $(OUT) me7sum.exe me7sum.dll -C $(MAKEDIR) ME7Check.exe README.md INSTALL.md

clean:
	if exist $(OUT) rmdir /s /q $(OUT)
