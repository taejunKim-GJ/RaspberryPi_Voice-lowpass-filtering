KDIR := /lib/modules/$(shell uname -r)/build
PWD := $(shell pwd)

obj-m := dsp_isr_fir.o

all: coeffs module user

# C언어 빌드 전 파이썬 스크립트를 먼저 실행하여 헤더 파일 생성
coeffs:
	python3 generate_coeffs.py

module: coeffs
	$(MAKE) -C $(KDIR) M=$(PWD) modules

user:
	gcc -O2 -Wall -Wextra -Wno-unused-result dsp_user_io.c -lsndfile -lpthread -o dsp_user_io

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
	rm -f dsp_user_io fir_coeffs.h
