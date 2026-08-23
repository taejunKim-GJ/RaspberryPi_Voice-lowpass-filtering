#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

int main(int argc, char *argv[]) {
    if (argc != 3) {
        printf("Usage: %s <input.wav> <output_prefix>\n", argv[0]);
        return 1;
    }

    const char *input_file = argv[1];
    const char *prefix = argv[2];
    char original_file[256], filtered_file[256];

    snprintf(original_file, sizeof(original_file), "%s_original.wav", prefix);
    snprintf(filtered_file, sizeof(filtered_file), "%s_filtered.wav", prefix);

    FILE *fin = fopen(input_file, "rb");
    if (!fin) {
        perror("Cannot open input file");
        return 1;
    }

    char riff[4], wave[4];
    uint32_t file_size;
    if (fread(riff, 1, 4, fin) != 4) return 1;
    if (fread(&file_size, 4, 1, fin) != 1) return 1;
    if (fread(wave, 1, 4, fin) != 4) return 1;

    if (memcmp(riff, "RIFF", 4) != 0 || memcmp(wave, "WAVE", 4) != 0) {
        fprintf(stderr, "Error: Not a valid WAV file\n");
        fclose(fin);
        return 1;
    }

    uint16_t audio_format = 0, num_channels = 0, bits_per_sample = 0;
    uint32_t sample_rate = 0, data_offset = 0, data_size = 0;

    /* Parse WAV header chunks */
    while (1) {
        char chunk_id[4];
        uint32_t chunk_size;
        if (fread(chunk_id, 1, 4, fin) != 4) break;
        if (fread(&chunk_size, 4, 1, fin) != 1) break;

        if (memcmp(chunk_id, "fmt ", 4) == 0) {
            fread(&audio_format, 2, 1, fin);
            fread(&num_channels, 2, 1, fin);
            fread(&sample_rate, 4, 1, fin);
            fseek(fin, 6, SEEK_CUR);
            fread(&bits_per_sample, 2, 1, fin);
            fseek(fin, chunk_size - 16, SEEK_CUR);
        } else if (memcmp(chunk_id, "data", 4) == 0) {
            data_offset = ftell(fin);
            data_size = chunk_size;
            break;
        } else {
            fseek(fin, chunk_size, SEEK_CUR);
        }
    }

    if (data_offset == 0) {
        fprintf(stderr, "Error: No data chunk found\n");
        fclose(fin);
        return 1;
    }

    /* Enforce 8kHz, Mono, 16-bit constraints */
    if (sample_rate != 8000 || num_channels != 1 || bits_per_sample != 16) {
        fprintf(stderr, "ERROR: Target must be 8000Hz, Mono, 16-bit\n");
        fclose(fin);
        return 1;
    }

    uint32_t total_samples = data_size / 2;

    /* 1. Extract and save the original PCM as a reference copy */
    fseek(fin, 0, SEEK_SET);
    FILE *forig = fopen(original_file, "wb");
    if (forig) {
        uint8_t buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), fin)) > 0) {
            fwrite(buf, 1, n, forig);
        }
        fclose(forig);
    }

    /* 2. Process data through Kernel DSP */
    fseek(fin, data_offset, SEEK_SET);

    int fd_in = open("/dev/dsp_in", O_WRONLY);
    int fd_out = open("/dev/dsp_out", O_RDONLY);
    if (fd_in < 0 || fd_out < 0) {
        perror("Cannot open /dev/dsp_in or /dev/dsp_out (Is module loaded?)");
        if (fd_in >= 0) close(fd_in);
        if (fd_out >= 0) close(fd_out);
        fclose(fin);
        return 1;
    }

    FILE *fout = fopen(filtered_file, "wb");
    if (!fout) {
        perror("Cannot create filtered file");
        close(fd_in); close(fd_out); fclose(fin);
        return 1;
    }

    /* Write new WAV header for the filtered file */
    fwrite("RIFF", 1, 4, fout);
    uint32_t out_file_size = 36 + data_size;
    fwrite(&out_file_size, 4, 1, fout);
    fwrite("WAVE", 1, 4, fout);
    fwrite("fmt ", 1, 4, fout);
    uint32_t fmt_size = 16;
    fwrite(&fmt_size, 4, 1, fout);
    fwrite(&audio_format, 2, 1, fout);
    fwrite(&num_channels, 2, 1, fout);
    fwrite(&sample_rate, 4, 1, fout);
    uint32_t byte_rate = sample_rate * 2;
    uint16_t block_align = 2;
    fwrite(&byte_rate, 4, 1, fout);
    fwrite(&block_align, 2, 1, fout);
    fwrite(&bits_per_sample, 2, 1, fout);
    fwrite("data", 1, 4, fout);
    fwrite(&data_size, 4, 1, fout);

    /* Pump samples to kernel and receive filtered results */
    uint32_t processed = 0;
    uint16_t buffer[1024];

    while (processed < total_samples) {
        size_t to_read = (total_samples - processed < 1024) ? (total_samples - processed) : 1024;
        size_t read_samples = fread(buffer, 2, to_read, fin);
        if (read_samples == 0) break;

        write(fd_in, buffer, read_samples * 2);

        size_t total_got = 0;
        while (total_got < read_samples) {
            ssize_t got = read(fd_out, (char*)buffer + (total_got * 2), (read_samples - total_got) * 2);
            if (got <= 0) break;
            total_got += got / 2;
        }

        fwrite(buffer, 2, read_samples, fout);
        processed += read_samples;
    }

    fclose(fout);
    close(fd_in);
    close(fd_out);
    fclose(fin);

    printf("✓ Processing complete: %s\n", filtered_file);
    return 0;
}
