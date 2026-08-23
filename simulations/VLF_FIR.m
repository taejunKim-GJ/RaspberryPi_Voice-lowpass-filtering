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

% 오디오 배열 길이 및 X축(시간) 배열 생성
L = length(xw_i);
t = (0:L-1) / Fs;  % 0초부터 3초까지 정확히 L개의 점 생성


%% [2] FIR 필터 직접 설계
fc = 1000;              % 차단 주파수 (Hz)
wc = 2*pi*fc;
Ts = 1/Fs; 


% 3초 동안의 전체 길이 24000개가 아닌, 적절한 길이(예: 101-tap)로 제한하여 대칭 생성
N_taps = 101;           
M = floor(N_taps / 2);  
t_filter = (-M:M) * Ts; % -시간부터 +시간까지의 '필터 전용' 시간 축
t_filter_causal = (0:(N_taps-1)) * Ts;  % 하드웨어와 동일하게 필터를 인과적(Causal)으로 만들기 위해 시간축을 0부터 시작하도록 M만큼 딜레이


% Sinc 필터 생성 (대칭형)
h = sin(wc * t_filter) ./ (pi * t_filter); 
h(M+1) = wc / pi;      % 정중앙(t=0) 분모 0 에러 방지 (MATLAB은 '0'이 아니라 '1'부터 시작한다)

% 윈도윙 (Rectangular 대신 Hamming을 쓰면 H(f)가 훨씬 직사각형에 가까워집니다)
wd = hamming(N_taps); 
h = h .* wd';
h = h / sum(h)      % Gain 정규화

% 필터링 연산 (Convolution)
y_conv = conv(xw_i, h);
y_filtered = y_conv(1:L);


%% [3] 시간 영역 (Time Domain) 시각화 - Figure 1
figure('Name', 'Time Domain Analysis', 'Position', [100, 100, 800, 600]);

% 1. 필터링 전 입력 신호 (x)
subplot(3,1,1);
plot(t, xw_i);
title('1. Original Input Signal x(t)');
xlabel('Time (sec)'); ylabel('Amplitude'); grid on;

% 2. 필터의 임펄스 응답 (h)
subplot(3,1,2);
stem(t_filter_causal, h, 'Color', 'r');
xlim([0 3]);
title('2. Filter Impulse Response h(t)');
xlabel('Time (sec)'); ylabel('Amplitude'); grid on;

% 3. 필터링 후 출력 신호 (y)
subplot(3,1,3);
plot(t, y_filtered);
title(sprintf('3. Filtered Output Signal y(t) - fc=%dHz', fc));
xlabel('Time (sec)'); ylabel('Amplitude'); grid on;

% 4. 필터의 임펄스 응답 (h)
figure('Name', 'Time Domain Analysis');
stem(t_filter_causal, h, 'Color', 'r');
% xlim([0 3]);
title('2. Filter Impulse Response h(t)');
xlabel('Time (sec)'); ylabel('Amplitude'); grid on;


%% [4] 주파수 영역 (Frequency Domain) 분석 및 시각화 - Figure 2
NFFT = 2^nextpow2(L);   % Zero-padding을 위한 2의 제곱수
f = Fs/2 * linspace(0, 1, NFFT/2); % 0 ~ 4000Hz (나이퀴스트 주파수) 주파수 축

figure('Name', 'Frequency Domain Analysis', 'Position', [900, 100, 800, 600]);

% 1. 필터링 전 신호의 스펙트럼 (|X(f)|)
Y_in = fft(xw_i, NFFT) / L;
subplot(3,1,1);
plot(f, 2*abs(Y_in(1:NFFT/2)));
ylim([0 0.15]);
title('1. Spectrum of Original Signal |X(f)|');
xlabel('Frequency (Hz)'); ylabel('Magnitude'); grid on;

% 2. 필터의 주파수 응답 (|H(f)|)
% 필터 자체가 주파수 영역에서 어떻게 생겼는지 FFT를 통해 확인
H_mag = abs(fft(h, NFFT)); 
subplot(3,1,2);
plot(f, H_mag(1:NFFT/2), 'Color', 'r');
ylim([0 1.5]); % 깁스 현상으로 인한 오버슈트를 무시하고 Y축을 1.5까지만 고정
title('2. Filter Frequency Response |H(f)| (Low-pass form)');
xlabel('Frequency (Hz)'); ylabel('Magnitude'); grid on;

% 3. 필터링 후 신호의 스펙트럼 (|Y(f)|)
Y_out = fft(y_filtered, NFFT) / L;
subplot(3,1,3);
plot(f, 2*abs(Y_out(1:NFFT/2)));
ylim([0 0.15]);
title('3. Spectrum of Filtered Signal |Y(f)|');
xlabel('Frequency (Hz)'); ylabel('Magnitude'); grid on;



% 필터의 주파수 응답 (크기가 아닌 '위상'을 시각화)
H_phase = unwrap(angle(fft(h, NFFT))); % unwrap은 각도가 +180 ~ -180을 넘어갈 때 선을 예쁘게 이어줍니다.
figure('Name', 'Phase Response');
plot(f, H_phase(1:NFFT/2), 'LineWidth', 2);
title('Phase Response of FIR Filter (Linear Phase)');
xlabel('Frequency (Hz)'); ylabel('Phase (Radians)'); grid on;

% filter's pole, zero
figure('Name', 'Pole-Zero Map (Stability Check)');
zplane(h, 1); % FIR 필터는 분자(B)가 h이고, 분모(A)가 1인 시스템입니다. (N차방정식을 풀어야하므로, 1000탭 이상이면 금지)
title('Pole-Zero Map of FIR Filter');


%% [5] 결과 확인 (청음)
disp('필터링된 소리를 재생합니다.');
player_filtered = audioplayer(y_filtered, Fs);
playblocking(player_filtered);
