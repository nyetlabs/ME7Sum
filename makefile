# FOR MSVSS nmake only

TARGET = me7sum.exe
SOURCES = crc32.c me7sum.c image.c str.c range.c rsa.c md5.c \
	os/pgetopt.c \
	csum/common.c csum/reg.c csum/vag-me74.c csum/page-ends.c csum/vag-csum.c csum/me72-me78.c csum/m38.c \
	family/me72.c family/me74.c family/me78.c family/vag-family.c
LIBRARIES = Ws2_32.lib mpir/mpir-2017.lib

CFLAGS = /O2 /I. -D__GIT_VERSION=\"$(GIT_VERSION)\"

all: $(TARGET)
$(TARGET):$(SOURCES)
	cl /EHsc /Fe$@ $(CFLAGS) /Tc $(SOURCES) $(LIBRARIES)

clean:
	del $(TARGET) *.obj 2>nul
