# FOR MSVSS nmake only

TARGET = me7sum.exe
SOURCES = crc32.c me7sum.c image.c str.c range.c rsa.c md5.c \
	os/pgetopt.c \
	csum/common.c csum/reg.c csum/vag-me74.c csum/page-ends.c csum/vag-csum.c csum/me72-me78.c csum/m38.c \
	family/me72.c family/me74.c family/me78.c family/vag-family.c
LIBRARIES = Ws2_32.lib mpir/mpir-2017.lib

CFLAGS = /O2 /I. -D__GIT_VERSION=\"$(GIT_VERSION)\"

DLL = me7sum.dll
PLUGIN = plugin/slots.c plugin/tunerpro.c

all: $(TARGET) $(DLL)
$(TARGET):$(SOURCES)
	cl /EHsc /Fe$@ $(CFLAGS) /Tc $(SOURCES) $(LIBRARIES)

$(DLL): $(SOURCES) $(PLUGIN) plugin/me7sum.def
	cl /nologo /EHsc /LD /Fe$@ $(CFLAGS) /Tc $(SOURCES) $(PLUGIN) $(LIBRARIES) /link /DEF:plugin\me7sum.def
	dumpbin /nologo /exports $@ > me7sum.exports
	findstr /C:"MMCSCalculateChecksum" me7sum.exports
	findstr /C:"MMCSGetChecksumInfo" me7sum.exports
	findstr /C:"MMCSGetChecksumPluginInfo" me7sum.exports
	findstr /C:"MMCSGetLastErrorMessage" me7sum.exports
	findstr /C:"MMMH" me7sum.exports
	del me7sum.exports

clean:
	del $(TARGET) $(DLL) me7sum.lib me7sum.exp me7sum.exports *.obj 2>nul
