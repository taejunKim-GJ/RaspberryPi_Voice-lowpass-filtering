clear; clc; close all;

%% [1] 환경 설정 및 데이터 획득 (Data Acquisition)
USE_MIC = false;        % true: 마이크 녹음, false: 기존 파일 로드
FILENAME = 'my_noise_test_2000Hz.wav'; 
Fs = 8000;              % 샘플링 주파수
Tf = 3;                 % 기준 녹음 시간

if USE_MIC
    disp('마이크 녹음을 시작합니다. 3초간 노이즈와 함께 말해주세요...');
    recObj = audiorecorder(Fs, 16, 1); 
    recordblocking(recObj, Tf); 
    xw_i = getaudiodata(recObj, 'double');
    audiowrite(FILENAME, xw_i, Fs);
    disp('녹음 완료 및 파일 저장됨!');
else
    [xw_i, Fs] = audioread(FILENAME);
    if size(xw_i, 2) > 1, xw_i = mean(xw_i, 2); end % 모노 변환
end

L = length(xw_i);
t = (0:L-1) / Fs;


%% [2] IIR 필터 설계 (Bilinear Transform & 2nd Order Butterworth)
fc = 1000;              % 차단 주파수 (Hz)
wc = 2*pi*fc;           % wa_prewarped = 2 * Fs * tan((2 * pi * fc) / (2 * Fs));
Ts = 1/Fs; 

% 1. 아날로그 LPF 프로토타입 (2차 버터워스 전달함수 H(s)) 생성
% H(s) = wc^2 / (s^2 + sqrt(2)*wc*s + wc^2)
num = [wc^2]; 
den = [1, sqrt(2)*wc, wc^2]; 

% 2. 쌍선형 변환 (Bilinear Transform)을 통한 아날로그 -> 디지털(z) 변환
[b, a] = bilinear(num, den, Fs, fc) % b: 분자 계수, a: 분모(피드백) 계수. 4번째 인자로 fc를 넣어주면 내부에서 Prewarping

% =========================================================================
Wn = fc / (Fs/2);           % 정규화 주파수 (0 ~ 1 사이의 값으로 변환, MATLAB 국룰)
% FILTER_ORDER = 20;
% choose 1 of 3
% [b, a] = butter(FILTER_ORDER, Wn)    
% [b, a] = cheby1(FILTER_ORDER, 1, Wn)
% [b, a] = ellip(FILTER_ORDER, 1, 50, Wn)
% =========================================================================

% 3. 필터링 연산 (Difference Equation 연산)
% IIR은 conv()가 아닌 과거의 출력을 피드백하는 filter() 함수를 써야 진짜입니다.
y_filtered = filter(b, a, xw_i);

% (시각화용) IIR의 무한한 임펄스 응답 h[n] 추출
% 델타 함수(첫 값만 1)를 필터에 통과시키면 h[n]이 튀어나옵니다.
delta = [1; zeros(L-1, 1)];
h_iir = filter(b, a, delta);


%% [3] 시간 영역 (Time Domain) 시각화 - Figure 1
figure('Name', 'Time Domain Analysis (IIR)', 'Position', [100, 100, 800, 600]);

% 1. 필터링 전 입력 신호
subplot(3,1,1);
plot(t, xw_i);
title('1. Original Input Signal x(t)');
xlabel('Time (sec)'); ylabel('Amplitude'); grid on;
% xlim([0 0.05]);
% xlim([1 1.1]);

% 2. 필터의 임펄스 응답 (h) - 영원히 0으로 수렴해가는 IIR의 꼬리 확인
subplot(3,1,2);
stem(t, h_iir, 'Color', 'r');
title('2. IIR Filter Impulse Response h[n] (Infinite Taps)');
xlabel('Time (sec)'); ylabel('Amplitude'); grid on;
% xlim([0 0.05]); 
% xlim([1 1.1]);

% 3. 필터링 후 출력 신호
subplot(3,1,3);
plot(t, y_filtered);
title(sprintf('3. Filtered Output Signal y(t) - IIR (fc=%dHz)', fc));
xlabel('Time (sec)'); ylabel('Amplitude'); grid on;
% xlim([0 0.05]); 
% xlim([1 1.1]);


%% [4] 주파수 영역 (Frequency Domain) 분석 및 시각화 - Figure 2
NFFT = 2^nextpow2(L);   
f = Fs/2 * linspace(0, 1, NFFT/2); 

figure('Name', 'Frequency Domain Analysis (IIR)', 'Position', [900, 100, 800, 600]);

% 1. 입력 스펙트럼
Y_in = fft(xw_i, NFFT) / L;
subplot(3,1,1);
plot(f, 2*abs(Y_in(1:NFFT/2)));
ylim([0 0.15]);
title('1. Spectrum of Original Signal |X(f)|');
xlabel('Frequency (Hz)'); ylabel('Magnitude'); grid on;

% 2. IIR 필터의 주파수 응답 (|H(f)|)
% IIR은 a, b 계수가 분리되어 있으므로 fft() 대신 freqz()를 써서 구합니다.
[H_mag, ~] = freqz(b, a, NFFT/2, Fs);
subplot(3,1,2);
plot(f, abs(H_mag), 'Color', 'r');
ylim([0 1.5]); 
title('2. IIR Frequency Response |H(f)|');
xlabel('Frequency (Hz)'); ylabel('Magnitude'); grid on;

% 3. 출력 스펙트럼
Y_out = fft(y_filtered, NFFT) / L;
subplot(3,1,3);
plot(f, 2*abs(Y_out(1:NFFT/2)));
ylim([0 0.15]);
title('3. Spectrum of Filtered Signal |Y(f)|');
xlabel('Frequency (Hz)'); ylabel('Magnitude'); grid on;



% 1. 위상 응답 (비선형 위상)
H_phase = unwrap(angle(H_mag));
figure('Name', 'Phase Response');
plot(f, H_phase, 'LineWidth', 2);
title('Phase Response (Non-Linear!)');
xlabel('Frequency (Hz)'); ylabel('Phase (Radians)'); grid on;

% 2. 극점-영점 맵 (안정도 확인)
figure('Name', 'Pole-Zero Map (Stability Check)');
zplane(b, a); % 분모 배열 'a'가 들어감으로써 극점이 원점을 벗어납니다.
title('Pole-Zero Map of IIR Filter');


%% [6] 결과 확인 (청음)
disp('IIR 필터링된 소리를 재생합니다.');
player_filtered = audioplayer(y_filtered, Fs);
playblocking(player_filtered);