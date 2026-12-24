# JLI
![JLI Logo](https://github.com/user-attachments/assets/11087289-967d-4459-8d7e-2fc79a02f12e)

JLI is a lossy, fast, and dead simple image compression algorithm.

JLI fills a unique middle ground between existing lossless and lossy image compression algorithms. JLI compresses about 40% better than PNG for most images with significantly less degradation than JPG's highest quality mode.

JLI is fast. Images are compressed in O(n) time for both encoding and decoding.

JLI is dead simple. The full spec fits entirely on this README.

## Inspiration
Obviously, I was inspired by QOI. For a while, I messed around with lossy image compression algorithms using some ideas from QOI, before I stumbled on JLI. I'm really happy with how JLI came out, and I hope it finds at least some niche use somewhere! :)

## File Extension
The suggested file extension for JLI images is '.jli'

## Versions
The JLI format reserves one byte to specify a version number, although the reference decoder never checks this byte. The JLI spec is most likely finalized as of December 2026.

## Usage
This repository includes jli_encode.exe and jli_decode.exe which implement the reference encoder and decoder in a user-friendly way.

.\jli_encode.exe <input-image> <output.jli> [--quality 0..13] [--reverse 0..3] [--rgb] [--huffman]

.\jli_decode.exe <input.jli> <output.png>

## Performance
The following data was collected from ~1000 benchmark images.

![JLI Performance](https://github.com/user-attachments/assets/e78bdaf3-5a53-4273-b161-4077dee2ae8e)

![JLI Charts](https://github.com/user-attachments/assets/2739b845-ba26-425e-ab74-46e6af1c1772)

## Specification
(This is an initial version of the spec. I will add more detail later)

A JLI file consists of a 18-byte header, followed by any number of data blocks and a 4-byte end marker.
### Header

4-byte magic “JLIf”

4 byte image width in pixels

4 byte image height in pixels

1 byte version number

1 byte settings bitfield

4 byte first pixel (top left corner)

### Logic

Images are encoded in a way controlled by the R parameter in the settings. By default, pixels are encoded row by row, left to right, top to bottom.
	If R=1, then odd-numbered rows are flipped horizontally before encoding.
	If R=2, then the pixels are shifted in a spiral orientation.

After encoding, the bitstream may be huffman encoded as well.

The decoder and encoder start with the first pixel as specified in the header. Pixels are encoded as:

- A run of the previous pixel
- An index into an array of previously seen pixels
- A lossy difference to the previous pixel value in r,g,b
- Full RGB or RGBA values

Images are always 32 bits (RGBA) internally. If there is no transparency, A is assumed to be 255 everywhere.

A running array[48] (zero initialized) of previously seen pixel values is maintained by the encoder and decoder. Each pixel that is seen is put into this array at the given hash function:
- indexPos=(r*5+g*7+b*15+a*21) % 48

A running array[14] (-1 initialized) of previously issued Large Code commands is maintained by the encoder and decoder. Each Large Code command is inserted into the start of the array, and the last one is removed.

Each block starts with a tag, followed by a number of data bits. All blocks are byte-aligned.

The end marker is 0x00\0x00\0x00\0x00

The encoding starts by converting the image to YCbCr if Y is set in the settings bit, then shuffled depending on the R bits.

### Blocks

The possible data blocks are, in the order they must be checked for when decoding:

### Large Diff

0b00MMMMMr rrgggbbb

M: Multiplier


If M < 16, then the multiplier is M-8

If M > 16, then the multiplier is

2*M - 8 if M>24
  
2*M - 24 if M < 24

r: Red channel difference (-1..6)

g: Green channel difference (-1..6)

b: Blue channel difference (-1..6)

### Index
0b01XXXXXX
X: Index position (0..48)

### CMD Remember

0b0111XXXX

X: Command Cache position (0..16)

### Direct RGB

0b01111110 RRRRRRRR GGGGGGGG BBBBBBBB

R: Red channel value

G: Green channel value

B: Blue channel value

### Direct RGBA

0b011111111 RRRRRRRR GGGGGGGG BBBBBBBB AAAAAAAA

R: Red channel value

G: Green channel value

B: Blue channel value

A: Alpha channel value

### Small Diff

0b10rrggbb

r: Red channel difference (-2..1)

g: Green channel difference (-2..1)

b: Blue channel difference (-2..1)

### Run

0b11RRRRRR

R: Run length (1..62)

### Long Run

0b11111111 RRRRRRRR RRRRRRRR

R: Run length (62..65598)

