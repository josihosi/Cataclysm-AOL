# Use FTLC's native whole-program source input for the game's C++ translation units.
FTLC_AUX := $(filter $(ODIR)/third-party/% $(ODIR)/cata_allocator_c.o,$(OBJS))
FTLC_MAIN := $(filter-out $(FTLC_AUX),$(OBJS))
FTLC_INPUTS := $(foreach o,$(OBJS),$(if $(filter $(o),$(FTLC_AUX)),$(o),$(patsubst $(ODIR)/%.o,$(SRC_DIR)/%.cpp,$(o))))
.PHONY: ftlc-terminal
ftlc-terminal: $(FTLC_AUX)
	@echo "FTLC inputs: $(words $(FTLC_MAIN)) game C++ sources and $(words $(FTLC_AUX)) auxiliary objects"
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -j4 -fno-omit-frame-pointer -o $(TARGET) $(FTLC_INPUTS) $(LDFLAGS)
