//---------------------------------------------------------------------------
// Example: 
//        Model  - XX_XX_XX
//        IC     - NT35521
//        Width  - 720
//        Height - 1280
//
// Disclaimer:
//   This C source code is intended as a design reference
//   which illustrates how these types of functions can be implemented.
//   It is the user's responsibility to verify their design for
//   consistency and functionality through the use of formal
//   verification methods.  LCD Studio provides no warranty regarding the use 
//   or functionality of this code.
//---------------------------------------------------------------------------

U16 B0[17]={0xB0,0x00,0x00,0x00,0x09,0x00,0x1A,0x00,0x2A,0x00,0x3B,0x00,0x5C,0x00,0x7A,0x00,0xA7};	
U16 B1[17]={0xB1,0x00,0xCC,0x01,0x09,0x01,0x3B,0x01,0x8B,0x01,0xCF,0x01,0xD1,0x02,0x11,0x02,0x5D};
U16 B2[17]={0xB2,0x02,0x88,0x02,0xCB,0x02,0xEB,0x03,0x26,0x03,0x48,0x03,0x76,0x03,0x95,0x03,0xBE};

U16 D5[12]={0xD5,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00};
U16 D6[12]={0xD6,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00};
U16 D7[12]={0xD7,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00};

/**************************************************/		
// I2C power module controller		
/**************************************************/ 
//
void DisplayOn()
{		
	Set_POWER(1,1,1,1);//1.8V ON, 2.8V ON, 5V ON, BL ON
}
//
void PowerOffSequence()
{
	DCS_Short_Write_NP(0x28);
	Delay(200);
	DCS_Short_Write_NP(0x10);
	Delay(100);
	Set_STANDBY();//Video transfer stop
	Delay(50);

	Wait_Key(1000);

	Set_RESET(1,0);//MIPI RESET 1, LCD RESET 0
	Delay(50);
	Set_RESET(0,0);//MIPI RESET 0, LCD RESET 0
	Delay(50);

	Set_POWER(1,1,0,1);//1.8V ON, 2.8V ON, 5V OFF, BL ON
	Delay(150);

	Set_BOOST(4.5, 4.5, 0x81, 50);//VDD, VEE, OFF:VDD->VEE, 10ms
	Delay(50);

	Set_DC2DC(0, 0, 0);
	//Delay(100);



	Set_POWER(1,0,0,1);//1.8V ON, 2.8V OFF, 5V OFF, BL ON
	Delay(150);
	Set_POWER(0,0,0,0);//1.8V OFF, 2.8V OFF, 5V OFF, BL OFF
}

/**************************************************/		
// Read function (Option)		
/**************************************************/ 
//
void ReadOperation()
{
	//Clean memory: BUFFER	
	memset(0);//BUFFER size: 8 Bytes

	//Read value to BUFFER
	DCS_Short_Read_NP(0x04, 3, BUFFER+0);
 //  Generic_Short_Write_1P(0x51,0x00);
}

void main()
{
	Set_RESET(1,1);//MIPI RESET 1, LCD RESET 1
	Delay(200);

	Set_POWER(1,0,0,0);//1.8V ON, 2.8V OFF, 5V OFF, BL OFF
	Delay(150);
	Set_POWER(1,1,1,1);//1.8V ON, 2.8V ON, 5V ON, BL OFF
	Delay(150);

	Set_BOOST(4.5, 4.5, 0x01, 50);//VDD, VEE, ON:VDD->VEE, 10ms
	Delay(50);

	//t_DC2DC(4.5, 4.5, 4.5);// 
	//Delay(100);

	Set_DC2DC(4.5, 4.5,3.5);
	Delay(100);
	
	//Wait_Key(500);


	Set_RESET(0,0);//MIPI RESET 0, LCD RESET 0
	Delay(100);
	Set_RESET(1,1);//MIPI RESET 1, LCD RESET 1
	Delay(200);

	//Tips:	Set_BOOST([0], [1], [2], [3])
	//		[0]	VDD
	//		[1]	VEE
	//		[2]	Power On:	0x01 VDD On -> Delay -> VEE On
	//					0x02 VEE On -> Delay -> VDD On
	//					0x03 Both On Together
	//			Power Off:	0x81 VDD Off -> Delay -> VEE Off
	//					0x82 VEE Off -> Delay -> VDD Off
	//					0x83 Both Off Together
	//		[3]	Delay: Unit 200uS

	/*************************************************/
	//SSD2828 initial setting - LP mode
	/*************************************************/

	SSD_LANE(2, 850);

	//Tips:	SSD_LANE([0], [1])
	//		[0]	Lane Select:	1 - 1 Lane
	//						2 - 2 Lane
	//						3 - 3 Lane
	//						4 - 4 Lane
	//		[1]	Lane Speed:	0 - Auto setting (Only for Non-burst mode)
	//						x - User setting (Mbps per lane)

	/**************************************************/		
	//LCDD (Peripheral) Setting		
     /**************************************************/
///////////SD5207_VISIONOX_325_CMD_20260622_V00_Code.txt

SSD_SEND(0x11,0xF0, 0xA5, 0x0F, 0xF0);
SSD_SEND(0x11,0x6A, 0x11);
SSD_SEND(0x11,0x51, 0x03, 0xFF);//ÏîÄ¿ÓÃ3FF
SSD_SEND(0x11,0x35, 0x00);
SSD_SEND(0x11,0x53, 0x20);


DCS_Short_Write_NP(0x11); 
Delay(600);
DCS_Short_Write_NP(0x29);
Delay(500); 

//SSD_SEND(0x11,0xf9,0xf3);   //BIST  439101
//SSD_SEND(0x11, 0xF9, 0x73, 0x04, 0x00, 0xFF, 0x00);//bist
//DCS_Short_Read_NP(0xfe, 1, BUFFER+0);


//DCS_Short_Read_NP(0x05, 1, BUFFER+0);

	/*************************************************/
	//SSD2828 initial setting - HS mode
	/*************************************************/

	SSD_MODE(0,1);

	//Tips:	SSD_MODE([0], [1])
	//		[0]	Video Mode:	0 - Non burst mode with sync pulses
	//						1 - Non burst mode with sync events
	//						2 - Burst mode
	//						3 - Command mode
	//		[1]	HS Mode:		0 - No operation
	//						1 - Enable HS mode
}