PRIV = $(MIX_APP_PATH)/priv
OBJ = $(MIX_APP_PATH)/obj
NIF = $(PRIV)/greet_nif.so
# Two texts with \", which make gives to sh in one argument. On Windows, the
# libc of make must keep each \ and each " of it. For a command with no &&,
# make starts echo itself, and a PATH can have no echo.
NUMBER := $(shell test -d . && echo \"4\")
CFLAGS += -O2 -fPIC -I$(ERTS_INCLUDE_DIR) -DGREETING='"$(GREETING)"' -DNUMBER='$(NUMBER)' -DWORD=\"times\"
ifeq ($(shell uname -s),Darwin)
LDFLAGS += -undefined dynamic_lookup -dynamiclib
else
LDFLAGS += -shared
endif

all: $(NIF)

$(NIF): $(OBJ)/greet_nif.o | $(PRIV)
	$(CC) $(LDFLAGS) -o $@ $^

$(OBJ)/%.o: %.c | $(OBJ)
	$(CC) $(CFLAGS) -c -o $@ $<

$(PRIV) $(OBJ):
	mkdir -p $@

clean:
	rm -f $(NIF) $(OBJ)/*.o
