PRIV = $(MIX_APP_PATH)/priv
OBJ = $(MIX_APP_PATH)/obj
NIF = $(PRIV)/greet_nif.so
CFLAGS += -O2 -fPIC -I$(ERTS_INCLUDE_DIR) -DGREETING='"$(GREETING)"'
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
