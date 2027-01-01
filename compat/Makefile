# Standalone Linux build. No macOS SDK, Darling checkout or guest prefix.
OUT ?= ../build/compat
LLVM_CONFIG ?= llvm-config
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -g
CXXFLAGS ?= -O2 -g
WARN = -Wall -Wextra
ifeq (,$(shell command -v $(LLVM_CONFIG)))
$(error Cannot find $(LLVM_CONFIG). Install LLVM development files or set LLVM_CONFIG)
endif
LLVM_CXXFLAGS := $(shell $(LLVM_CONFIG) --cxxflags)
LLVM_LIBS := $(shell $(LLVM_CONFIG) --ldflags --libs object --system-libs)
ifeq (,$(shell $(PKG_CONFIG) --exists cairo-pdf && echo yes))
$(error Install pkg-config and Cairo development files with PDF support)
endif
PDF_CFLAGS := $(shell $(PKG_CONFIG) --cflags cairo-pdf)
PDF_LIBS := $(shell $(PKG_CONFIG) --libs cairo-pdf)
ifeq (,$(shell $(PKG_CONFIG) --exists libpng && echo yes))
$(error Install libpng development files with pkg-config support)
endif
PNG_CFLAGS := $(shell $(PKG_CONFIG) --cflags libpng)
PNG_LIBS := $(shell $(PKG_CONFIG) --libs libpng)
ifeq (,$(shell $(PKG_CONFIG) --exists icu-i18n icu-uc && echo yes))
$(error Install ICU development files with pkg-config support)
endif
ICU_CFLAGS := $(shell $(PKG_CONFIG) --cflags icu-i18n icu-uc)
ICU_LIBS := $(shell $(PKG_CONFIG) --libs icu-i18n icu-uc)
OBJS = $(OUT)/macho_run.o $(OUT)/macho_exports.o $(OUT)/macho_path.o $(OUT)/bindings.o \
       $(OUT)/vimage.o $(OUT)/vimage_converter.o \
       $(OUT)/coregraphics.o $(OUT)/cgcolor.o $(OUT)/cggeometry.o $(OUT)/cggeometry_dict.o $(OUT)/cgaffine.o $(OUT)/cgcontext.o \
       $(OUT)/cgcontext_path.o $(OUT)/cgpath.o $(OUT)/cgpath_stroke.o $(OUT)/cgbitmap.o $(OUT)/cgcontext_clip.o $(OUT)/cggradient.o \
       $(OUT)/cgpng.o $(OUT)/cf_object.o $(OUT)/cf_type.o $(OUT)/cfarray.o $(OUT)/cfdictionary.o \
       $(OUT)/cfnumber.o $(OUT)/cfuuid.o $(OUT)/cfdate.o $(OUT)/cftimezone.o \
       $(OUT)/cfdata.o $(OUT)/cfstring.o $(OUT)/cfstring_find.o $(OUT)/cfurl.o

$(OUT)/macho-run: $(OBJS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LLVM_LIBS) $(PDF_LIBS) $(PNG_LIBS) $(ICU_LIBS) -lm -pthread

$(OUT)/cgpng.o: CPPFLAGS += $(PNG_CFLAGS)
$(OUT)/cfstring_find.o $(OUT)/cftimezone.o: CPPFLAGS += $(ICU_CFLAGS)

$(OUT)/cgcontext.o $(OUT)/cgcontext_path.o $(OUT)/cgpath.o $(OUT)/cgcontext_clip.o $(OUT)/cgbitmap.o \
$(OUT)/cggradient.o: CPPFLAGS += $(PDF_CFLAGS)

$(OUT):
	mkdir -p $@

$(OUT)/%.o: %.cpp | $(OUT)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(WARN) $(LLVM_CXXFLAGS) -MMD -MP -c $< -o $@

$(OUT)/%.o: %.c | $(OUT)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -pthread -std=c11 -MMD -MP -c $< -o $@

-include $(OBJS:.o=.d)
