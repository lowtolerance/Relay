// The dashboard uses TAF's cell-width path. QuickJS has no Intl, but TAF
// initializes the optional grapheme-measurement path at module load time.
if (!globalThis.Intl) globalThis.Intl = {};
if (!Intl.Segmenter) Intl.Segmenter = class {
  *segment(text) {
    let index=0;
    for (const segment of text) { yield {index,segment}; index+=segment.length; }
  }
};
