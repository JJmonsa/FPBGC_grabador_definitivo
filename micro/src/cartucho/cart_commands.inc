// Casos USB de la extensión opcional de cartuchos.
    // Validar la sesión, recibir dirección y longitud, y leer dentro de una ventana ROM.
    case CMD_CART_READ: {
      if (!design_ready || streaming || !GPIO_ReadInputDataBit(GPIOA,CFG_DONE)) {
        enviar_nack(seq,NACK_STATE); break;
      }
      if (len != 4) { enviar_nack(seq,NACK_LEN); break; }
      uint16_t addr = ((uint16_t)datos[0] << 8) | datos[1];
      uint16_t n = ((uint16_t)datos[2] << 8) | datos[3];
      // Usar una suma de 32 bits para comprobar límites sin desbordar la dirección.
      uint32_t end = (uint32_t)addr + n;
      if (!n || n > CART_MAX_BYTES || addr >= 0x8000u ||
          end > (addr < 0x4000u ? 0x4000u : 0x8000u)) {
        enviar_nack(seq,NACK_LEN); break;
      }
      // La respuesta conserva la cabecera de cuatro bytes y agrega los datos leídos.
      uint8_t error = spi_cart_read(datos,n);
      if (error) enviar_nack(seq,error);
      else enviar_respuesta(RESP_CART_READ,seq,datos,n+4);
      break;
    }

    // Recibir una consulta de estado o un lote de páginas para la memoria NOR.
    case CMD_CART_PROGRAM: {
      if (!design_ready || streaming || !GPIO_ReadInputDataBit(GPIOA,CFG_DONE)) {
        enviar_nack(seq,NACK_STATE); break;
      }
      // Consulta no destructiva de capacidad MCU + FPGA.
      if (len==0) {
        uint8_t r[2]={0x93,spi_program_status()};
        enviar_respuesta(RESP_CART_PROGRAM,seq,r,2); break;
      }
      // Exigir al menos una página completa y un múltiplo de 32 bytes tras la cabecera.
      if (len<36 || len>MAX_DATOS || ((len-4)&31u)) { enviar_nack(seq,NACK_LEN); break; }
      uint16_t bank=((uint16_t)datos[0]<<8)|datos[1];
      uint16_t addr=((uint16_t)datos[2]<<8)|datos[3];
      // Banco 0 usa 0000–3FFF; los demás 4000–7FFF. No cruzar el límite ni desalinear páginas.
      if (bank>511 || (addr&31u) ||
          (bank==0 ? ((uint32_t)addr+len-4>0x4000u) :
                     (addr<0x4000u || (uint32_t)addr+len-4>0x8000u))) { enviar_nack(seq,NACK_LEN); break; }
      // Responder banco, dirección, número de páginas procesadas y código de resultado.
      uint8_t r[6]={datos[0],datos[1],datos[2],datos[3],0,0};
      r[5]=spi_program_batch(datos,len-4,&r[4]);
      enviar_respuesta(RESP_CART_PROGRAM,seq,r,6); break;
    }

