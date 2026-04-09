import serial
import time
import random
import threading
import sys
from flask import Flask, jsonify
from flask_cors import CORS
import logging

# --- CONFIGURATION ---
ARDUINO_PORT = 'COM3'  # <--- VERIFIE QUE C'EST BIEN COM3 (Gestionnaire de périphériques)
BAUD_RATE = 9600

# Paramètres de vitesse (Calibrés pour UNIT=200ms)
SEUIL_DOT_DASH = 400 
TIMEOUT_FIN_LETTRE = 0.8 

# Réduction du bruit de logs
log = logging.getLogger('werkzeug')
log.setLevel(logging.ERROR)

app = Flask(__name__)
CORS(app, resources={r"/*": {"origins": "*"}})

CODE_SECRET = "????"

# --- PARTIE WEB ---
@app.route('/')
def home():
    return "Serveur Python EN LIGNE"

@app.route('/get-code')
def donner_le_code():
    global CODE_SECRET
    chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
    CODE_SECRET = "".join(random.choice(chars) for _ in range(4))
    print(f"\n[SERVEUR] Nouveau code genere: {CODE_SECRET}")
    return jsonify({"code": CODE_SECRET})

def run_server():
    try:
        app.run(port=5000, debug=False, use_reloader=False)
    except Exception as e:
        print(f"Erreur Serveur Web: {e}")

# --- DECODAGE MORSE ---
MORSE_REVERSE = {
    '.-': 'A', '-...': 'B', '-.-.': 'C', '-..': 'D', '.': 'E', '..-.': 'F',
    '--.': 'G', '....': 'H', '..': 'I', '.---': 'J', '-.-': 'K', '.-..': 'L',
    '--': 'M', '-.': 'N', '---': 'O', '.--.': 'P', '--.-': 'Q', '.-.': 'R',
    '...': 'S', '-': 'T', '..-': 'U', '...-': 'V', '.--': 'W', '-..-': 'X',
    '-.--': 'Y', '--..': 'Z', '-----': '0', '.----': '1', '..---': '2',
    '...--': '3', '....-': '4', '.....': '5', '-....': '6', '--...': '7',
    '---..': '8', '----.': '9'
}

def decoder_loop():
    global CODE_SECRET
    ser = None
    print(f"--- Tentative connexion Arduino sur {ARDUINO_PORT}... ---")
    
    try:
        ser = serial.Serial(ARDUINO_PORT, BAUD_RATE, timeout=0.1)
        time.sleep(2) # On attend le reboot de l'Arduino
        ser.reset_input_buffer()
        print("--- ARDUINO CONNECTE & DECODEUR PRET ---")
    except Exception as e:
        print(f"[ERREUR CRITIQUE] Impossible d'ouvrir {ARDUINO_PORT}")
        print(f"Details: {e}")
        return

    current_sequence = ""
    last_signal_time = time.time()
    message_recu = ""

    while True:
        try:
            # 1. Lecture des données Arduino
            if ser and ser.in_waiting > 0:
                line = ser.readline().decode('ascii', errors='ignore').strip()
                now = time.time()
                
                if line.startswith("TIME:"):
                    try:
                        ms = int(line.split(":")[1])
                        # Filtrage du bruit (<50ms)
                        if ms > 50:
                            symbol = "." if ms < SEUIL_DOT_DASH else "-"
                            current_sequence += symbol
                            last_signal_time = now
                    except ValueError:
                        pass
            
            # 2. Détection fin de lettre (silence)
            now = time.time()
            if current_sequence and (now - last_signal_time > TIMEOUT_FIN_LETTRE):
                lettre = MORSE_REVERSE.get(current_sequence, '?')
                message_recu += lettre
                current_sequence = ""
                
                # print(f"Lettre reçue: {lettre}") # Debug optionnel

                # 3. Vérification du code complet (4 caractères)
                if len(message_recu) >= 4:
                    print("\n" + "="*40)
                    if message_recu == CODE_SECRET:
                        print(f" SUCCES ! Code RECU : {message_recu}")
                        print(" -> Envoi signal 'S' a l'Arduino...")
                        ser.write(b'S') # <--- ENVOIE SIGNAL SUCCES
                    else:
                        print(f" ECHEC. Code Recu : {message_recu} | Attendu : {CODE_SECRET}")
                        print(" -> Envoi signal 'F' a l'Arduino...")
                        ser.write(b'F') # <--- ENVOIE SIGNAL ECHEC
                    
                    print("="*40 + "\n")
                    message_recu = "" # Reset pour le prochain essai
            
            time.sleep(0.01) # Petite pause pour ne pas surcharger le CPU

        except Exception as e:
            print(f"Erreur dans la boucle: {e}")
            break

if __name__ == '__main__':
    # Lance le serveur Web en arrière-plan
    t = threading.Thread(target=run_server, daemon=True)
    t.start()
    
    # Lance la boucle principale de décodage
    decoder_loop()