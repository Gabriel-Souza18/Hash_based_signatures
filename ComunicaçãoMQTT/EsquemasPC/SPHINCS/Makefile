CC = gcc
CFLAGS = -Wall -O2 -Wno-unused-result -Wno-deprecated-declarations \
	-DHORST_T=1024 \
	-I../../../SPHINCS -I../../../HORST -I../../../WOTS -I../../../SHA256 -I../..
LDFLAGS = -lmosquitto -lsodium -lcrypto -lm

SOURCES = publisherSphincs.c \
	../../Utils/IO.c \
	../../../SPHINCS/sphincs.c \
	../../../SPHINCS/sphincs_address.c \
	../../../SPHINCS/ltree.c \
	../../../SPHINCS/xmss.c \
	../../../HORST/horst_tree.c \
	../../../WOTS/keys.c \
	../../../WOTS/prf.c \
	../../../SHA256/sha256.c
TARGET = publisherSphincs

all: $(TARGET)

$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) -o $@ $(SOURCES) $(LDFLAGS)

clean:
	rm -f $(TARGET)

.PHONY: all clean
