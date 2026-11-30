# FOR MSVSS nmake only

TARGET = me7sum.exe
SOURCES = crc32.c me7sum.c me72.c me74.c me78.c utils.c str.c range.c os/pgetopt.c rsa.c md5.c csum-common.c csum-vag-me74.c csum-page-ends.c csum-vag.c csum-me72-me78.c
LIBRARIES = Ws2_32.lib mpir/mpir-2017.lib

CFLAGS = /O2 -D__GIT_VERSION=\"$(GIT_VERSION)\"

all: $(TARGET)
$(TARGET):$(SOURCES)
	cl /EHsc /Fe$@ $(CFLAGS) /Tc $(SOURCES) $(LIBRARIES)

clean:
	del $(TARGET) *.obj 2>nul
