# JLI
JLI is a lossy, fast, and dead simple image compression algorithm.

JLI fills a unique middle ground between existing lossless and lossy image compression algorithms. JLI compresses about 40% better than PNG for most images with significantly less degradation than JPG's highest quality mode.
JLI is fast. Images are compressed in O(n) time for both encoding and decoding.
JLI is dead simple. The full spec is a three-page PDF.

## Inspiration
Obviously, I was inspired by QOI. For a while, I messed around with lossy image compression algorithms using some ideas from QOI, before I stumbled on JLI. I'm really happy with how JLI came out, and I hope it finds at least some niche use somewhere! :)

## File Extension
The suggested file extension for JLI images is '.jli'

## Versions
The JLI format reserves one byte to specify a version number, although the reference decoder never checks this byte. The JLI spec is most likely finalized as of December 2026.
